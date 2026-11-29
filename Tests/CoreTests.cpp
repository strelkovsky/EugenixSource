#include "Audio/SpatialMixer.hpp"
#include "Core/SceneSimulation.hpp"
#include "Core/SystemRegistry.hpp"
#include "Debug/DebugConsole.hpp"
#include "Graphics/RHI/RHI.hpp"
#include "Graphics/Scene.hpp"
#include "Input/IInputSystem.hpp"
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <iostream>
using namespace Eugenix;
void check(bool v)
{
    if (!v)
        throw std::runtime_error("test failed");
}

struct IA : ISystem
{
};

struct IB : ISystem
{
};

struct A : IA
{
    std::vector<std::string>& e;
    explicit A(std::vector<std::string>& events) : e(events)
    {
    }

    bool Initialize(SystemRegistry&) override
    {
        e.push_back("init A");
        return true;
    }

    void Shutdown() noexcept override
    {
        e.push_back("stop A");
    }
};

struct B : IB
{
    std::vector<std::string>& e;
    int mode;
    B(std::vector<std::string>& events, int m) : e(events), mode(m)
    {
    }

    bool Initialize(SystemRegistry& r) override
    {
        check(r.TryGet<IA>() != nullptr);
        e.push_back("init B");
        if (mode == 2)
            throw std::runtime_error("expected failure");
        return mode != 1;
    }

    void Shutdown() noexcept override
    {
        e.push_back("stop B");
    }
};
void test(int mode)
{
    std::vector<std::string> e;
    SystemRegistry r;
    r.Register<IB, B>(e, mode);
    r.Register<IA, A>(e);
    r.DependsOn<IB, IA>();
    bool threw = false;
    try
    {
        check(r.Initialize() == (mode == 0));
    }
    catch (const std::runtime_error&)
    {
        threw = true;
    }
    check(threw == (mode == 2));
    r.Shutdown();
    r.Shutdown();
    check(e == std::vector<std::string>({"init A", "init B", "stop B", "stop A"}));
    bool sealed = false;
    try
    {
        r.Register<IA, A>(e);
    }
    catch (const std::logic_error&)
    {
        sealed = true;
    }
    check(sealed);
}

namespace
{
    void TestDependencyGraph()
    {
        std::vector<std::string> events;
        {
            SystemRegistry systems;
            systems.Register<IA, A>(events);
            systems.UsesIfPresent<IA, IB>();
            check(systems.Initialize());
            systems.Shutdown();
            check(events == std::vector<std::string>({"init A", "stop A"}));
        }
        events.clear();
        {
            SystemRegistry systems;
            systems.Register<IA, A>(events);
            systems.Register<IB, B>(events, 0);
            systems.UsesIfPresent<IA, IB>();
            check(systems.Initialize());
            systems.Shutdown();
            check(events == std::vector<std::string>({"init B", "init A", "stop A", "stop B"}));
        }
        events.clear();
        for (const bool cycle : {false, true})
        {
            SystemRegistry systems;
            systems.Register<IA, A>(events);
            systems.DependsOn<IA, IB>();
            if (cycle)
            {
                systems.Register<IB, B>(events, 0);
                systems.DependsOn<IB, IA>();
            }
            bool rejected = false;
            try
            {
                systems.Initialize();
            }
            catch (const std::logic_error& error)
            {
                const std::string_view message(error.what());
                rejected = message.starts_with(cycle ? "Cyclic system dependency"
                                                     : "Missing system dependency");
            }
            check(rejected && events.empty());
        }
    }

    class TickRecorder final : public IScene
    {
    public:
        bool Initialize(SystemRegistry&) override
        {
            return true;
        }

        void Shutdown() noexcept override
        {
        }

        const SceneAssets& GetAssets() const noexcept override
        {
            return assets_;
        }

        void Tick(const SceneTickInput& input) override
        {
            ticks.push_back(input);
        }

        SceneFrame GetFrame(RHI::Extent2D) const override
        {
            throw std::logic_error("Simulation requested a render frame");
        }

        std::vector<SceneTickInput> ticks;

    private:
        SceneAssets assets_;
    };

    class ScriptedInput final : public IInputSystem
    {
    public:
        bool Initialize(SystemRegistry&) override
        {
            return true;
        }

        void Shutdown() noexcept override
        {
        }

        void Update() override
        {
        }

        const InputFrame& GetFrame() const noexcept override
        {
            return frame;
        }

        SceneCameraInput TakeCameraInput() noexcept override
        {
            const auto result = camera;
            camera.mouseX = 0.0f;
            camera.mouseY = 0.0f;
            camera.usePressed = false;
            camera.jumpPressed = false;
            return result;
        }

        InputFrame frame;
        SceneCameraInput camera;
    };

    void TestFixedSimulation()
    {
        constexpr double tick = SceneSimulation::TickSeconds;
        TickRecorder scene;
        ScriptedInput input;
        SceneSimulation simulation(scene, &input);
        input.camera = {.mouseX = 9.0f,
                        .mouseY = -4.0f,
                        .moveForward = 1,
                        .usePressed = true,
                        .jumpPressed = true,
                        .crouchHeld = true};
        input.frame.actions[static_cast<std::size_t>(InputAction::PauseAnimation)].held = true;

        simulation.Advance(tick * 0.5);
        check(scene.ticks.empty() && input.camera.usePressed && input.camera.jumpPressed);
        simulation.Advance(tick * 3.5);
        check(scene.ticks.size() == 4);
        for (std::size_t i = 0; i < scene.ticks.size(); ++i)
        {
            const auto& step = scene.ticks[i];
            check(step.deltaSeconds == static_cast<float>(tick) && step.pauseAnimation &&
                  step.camera.moveForward == 1);
            check(step.camera.usePressed == (i == 0));
            check(step.camera.jumpPressed == (i == 0) && step.camera.crouchHeld);
            check(step.camera.mouseX == (i == 0 ? 9.0f : 0.0f));
            check(step.camera.mouseY == (i == 0 ? -4.0f : 0.0f));
        }

        input.frame = {};
        simulation.Advance(10.0);
        check(scene.ticks.size() == 10 && !scene.ticks.back().pauseAnimation);
        simulation.Advance(0.0);
        check(scene.ticks.size() == 10);
    }

    void TestSessionConsole()
    {
        DebugConsole console;
        console.Execute("save");
        const auto quick = console.TakeSessionRequest();
        check(quick && quick->operation == SessionOperation::Save && quick->slot == "quick");
        check(!console.TakeSessionRequest());
        console.Execute("load relay_1");
        const auto named = console.TakeSessionRequest();
        check(named && named->operation == SessionOperation::Load && named->slot == "relay_1");
        console.Execute("save ../outside");
        check(!console.TakeSessionRequest());
        console.Execute("load quick extra");
        check(!console.TakeSessionRequest());
    }

    void TestSpatialMixer()
    {
        auto clip = std::make_shared<AudioClip>();
        clip->samples = {0.5f, -0.5f};
        SpatialMixer mixer;
        std::array<float, 4> samples{};
        mixer.ReplaceEmitters({{.clip = clip, .position = {1, 0, 0}, .radius = 4, .loop = true}},
                              {});
        mixer.Command(0, AudioCommand::Play);
        mixer.Mix(samples);
        check(samples[0] == 0 && samples[1] > 0.25f && samples[2] == 0 && samples[3] < -0.25f);
        const float nearGain = samples[1];
        mixer.SetListener({.position = {-1, 0, 0}, .right = {-1, 0, 0}});
        mixer.Mix(samples);
        check(samples[0] > 0 && samples[0] < nearGain && samples[1] == 0);
        mixer.SetEmitterPosition(0, {10, 0, 0});
        mixer.Mix(samples);
        check(samples == decltype(samples){} && mixer.IsPlaying(0));
        mixer.Command(0, AudioCommand::Toggle);
        check(!mixer.IsPlaying(0));
        mixer.Command(0, AudioCommand::Toggle);
        check(mixer.IsPlaying(0));
        mixer.ReplaceEmitters({}, {});
        mixer.Mix(samples);
        check(samples == decltype(samples){} && !mixer.IsPlaying(0));

        mixer.ReplaceEmitters({{.clip = clip}}, {});
        mixer.Command(0, AudioCommand::Play);
        mixer.Mix(samples);
        check(samples[0] > 0 && samples[1] == samples[0] && !mixer.IsPlaying(0));
        mixer.Command(0, AudioCommand::Play);
        mixer.Command(0, AudioCommand::Stop);
        mixer.Mix(samples);
        check(samples == decltype(samples){});
    }
} // namespace

int main()
{
    try
    {
        test(0);
        test(1);
        test(2);
        TestDependencyGraph();
        TestFixedSimulation();
        TestSessionConsole();
        TestSpatialMixer();
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
    std::cout << "Core tests passed\n";
}
