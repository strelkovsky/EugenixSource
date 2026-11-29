#include "Audio/SDLAudioSystem.hpp"
#include "Graphics/Vulkan/VulkanBackend.hpp"
#include "Graphics/Vulkan/VulkanRenderer.hpp"
#include "Core/SceneSimulation.hpp"
#include "Core/LevelSession.hpp"
#include "Core/LevelTransition.hpp"
#include "Core/SystemRegistry.hpp"
#include "Core/Log.hpp"
#include "Debug/DebugConsole.hpp"
#include "Debug/ImGuiTools.hpp"
#include "Debug/LevelInspection.hpp"
#include "FileSystem/FileSystemModule.hpp"
#include "Platform/SDLPlatform.hpp"
#include "Graphics/TriangleGeometry.hpp"
#include "Resources/ImageLoader.hpp"
#include "Scene/EntityClassRegistry.hpp"
#include "Input/SDLInputSystem.hpp"
#include "GameModuleLoader.hpp"
#include "IGameModule.hpp"
#include <SDL3/SDL.h>
#include "triangle_vert.hpp"
#include "triangle_frag.hpp"
#include <algorithm>
#include <iostream>
#include <cstring>
#include <filesystem>
#include <string>
#include <string_view>
#include <array>
#include <span>
#include <stdexcept>
#include <vector>

namespace
{
    void RunSceneDemo(const std::filesystem::path& levelPath)
    {
        const Eugenix::GameModuleLoader game;
        const auto factory = game.GetFactory();
        int status = -1;
        if (factory("EugenixGame000", &status) != nullptr ||
            status != static_cast<int>(Eugenix::InterfaceResult::Unsupported) ||
            factory(nullptr, nullptr) != nullptr)
            throw std::runtime_error("Game module accepted an unsupported interface");

        Eugenix::SystemRegistry systems;
        auto& renderer = systems.Register<Eugenix::IRenderer, Eugenix::VulkanRenderer>();
        auto& scene = game.RegisterScene(systems, {.levelPath = levelPath, .log = &Eugenix::Log});
        auto& files = systems.RegisterFromFactory<Eugenix::IFileSystem>(&Eugenix::CreateInterface,
                                                                        Eugenix::FileSystemVersion);
        files.Mount(Eugenix::AssetsMount,
                    Eugenix::SDLPlatform::GetApplicationDataDirectory() / "Assets");
        auto& platform =
            systems.Register<Eugenix::IPlatform, Eugenix::SDLPlatform>(Eugenix::WindowDesc{
                .width = 320,
                .height = 240,
                .flags = SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN});
        auto& input = systems.Register<Eugenix::IInputSystem, Eugenix::SDLInputSystem>();
        Eugenix::SDLAudioSystem* audio = nullptr;
        if (levelPath.filename() == "transition_start.json" ||
            levelPath.filename() == "door_demo.json" ||
            levelPath.filename() == "animation_demo.json")
        {
            audio = &static_cast<Eugenix::SDLAudioSystem&>(
                systems.Register<Eugenix::IAudioSystem, Eugenix::SDLAudioSystem>());
            systems.DependsOn<Eugenix::IAudioSystem, Eugenix::IPlatform, Eugenix::IFileSystem>();
        }
        auto& console = systems.Register<Eugenix::DebugConsole, Eugenix::DebugConsole>();
        const auto* inspection = game.GetLevelInspection();
        auto* editor = game.GetLevelEditing();
        auto* ioEditor = game.GetLevelIoEditing();
        auto* ioStructure = game.GetLevelIoStructureEditing();
        auto* entityEditor = game.GetLevelEntityEditing();
        auto* entityRenamer = game.GetLevelEntityRenaming();
        auto* entityDuplicator = game.GetLevelEntityDuplication();
        auto* history = game.GetLevelEditHistory();
        const auto* viewport = game.GetLevelViewport();
        auto* entityClasses = game.GetLevelEntityClasses();
        auto* outputEditor = game.GetLevelOutputEditing();
        auto* parameterizedIo = game.GetParameterizedIo();
        auto* transition = game.GetLevelTransition();
        auto* session = game.GetLevelSession();
        if (!inspection || !editor || !ioEditor || !ioStructure || !entityEditor ||
            !entityRenamer || !entityDuplicator || !history || !viewport || !entityClasses ||
            !outputEditor || !parameterizedIo || !transition || !session || editor != ioEditor ||
            ioEditor != ioStructure || ioStructure != entityEditor ||
            entityEditor != entityRenamer || entityRenamer != entityDuplicator ||
            entityDuplicator != history)
            throw std::runtime_error(
                "Game module did not expose compatible level editing interfaces");
        auto& tools = systems.Register<Eugenix::ImGuiTools, Eugenix::ImGuiTools>(inspection,
                                                                                 editor,
                                                                                 ioStructure,
                                                                                 entityEditor,
                                                                                 entityRenamer,
                                                                                 entityDuplicator,
                                                                                 history);
        tools.SetLevelViewport(viewport);
        tools.SetEntityClasses(entityClasses);
        tools.SetOutputEditor(outputEditor);
        tools.SetParameterizedIo(parameterizedIo);
        systems.DependsOn<Eugenix::ImGuiTools, Eugenix::IPlatform, Eugenix::IScene>();
        systems.UsesIfPresent<Eugenix::ImGuiTools, Eugenix::DebugConsole>();
        systems.DependsOn<Eugenix::IInputSystem, Eugenix::IPlatform>();
        systems.UsesIfPresent<Eugenix::IInputSystem, Eugenix::ImGuiTools>();
        systems.DependsOn<Eugenix::IRenderer, Eugenix::IPlatform, Eugenix::IScene>();
        systems.UsesIfPresent<Eugenix::IRenderer,
                              Eugenix::IInputSystem,
                              Eugenix::DebugConsole,
                              Eugenix::ImGuiTools>();
        if (!systems.Initialize())
            throw std::runtime_error("Could not initialize scene demo");

        const auto spawn = scene.GetFrame({320, 240}).camera.view;
        Eugenix::SceneSimulation simulation(scene, &input);
        auto render = [&]()
        {
            for (int i = 0; i < 8; ++i)
            {
                platform.PollEvents();
                input.Update();
                simulation.Advance(Eugenix::SceneSimulation::TickSeconds);
                renderer.RenderFrame();
                SDL_Delay(8);
            }
        };
        render();
        if (levelPath.filename() == "animation_demo.json")
        {
            const auto arm = [&]
            {
                const auto frame = scene.GetFrame({320, 240});
                const auto part = std::ranges::find_if(
                    frame.instances,
                    [](const auto& instance) { return !instance.deformedVertices.empty(); });
                if (part == frame.instances.end())
                    throw std::runtime_error("Animation demo has no deformed vertices");
                return part->deformedVertices.back().position;
            };
            const auto initial = arm();
            if (!audio || !audio->HasOutput() || audio->IsPlaying(0))
                throw std::runtime_error("Animation demo click must be silent at spawn");
            scene.Tick({.deltaSeconds = 0.25f, .camera = {.usePressed = true}});
            scene.Tick({.deltaSeconds = 0.25f});
            render();
            if (arm() == initial || audio->IsPlaying(0))
                throw std::runtime_error("Latch must deform before playing its click");
            scene.Tick({.deltaSeconds = 0.06f});
            if (!audio->IsPlaying(0))
                throw std::runtime_error("Opening marker did not play the SDL click");
            scene.Tick({.deltaSeconds = 0.6f});
            const auto open = arm();
            SDL_Delay(160);
            if (open == initial || audio->IsPlaying(0))
                throw std::runtime_error(
                    "The latch did not open or the first click did not finish");
            scene.Tick({.camera = {.usePressed = true}});
            scene.Tick({.deltaSeconds = 0.59f});
            if (arm() == open || audio->IsPlaying(0))
                throw std::runtime_error(
                    "The latch did not start closing, or clicked before 0.60 seconds");
            scene.Tick({.deltaSeconds = 0.02f});
            if (!audio->IsPlaying(0))
                throw std::runtime_error("Closing marker did not play the SDL click");
            scene.Tick({.deltaSeconds = 0.7f});
            if (arm() != initial)
                throw std::runtime_error("The latch did not return to the closed pose");
            render();

            scene.Tick({.camera = {.usePressed = true}});
            scene.Tick({.deltaSeconds = 0.16f});
            renderer.RenderFrame();
            const auto beforeReverse = arm();
            scene.Tick({.camera = {.usePressed = true}});
            if (arm() != beforeReverse)
                throw std::runtime_error("The latch jumped when switching clips");
            scene.Tick({.deltaSeconds = 0.04f});
            renderer.RenderFrame();
            if (arm() == beforeReverse || arm() == initial)
                throw std::runtime_error("The latch has no intermediate pose after switching clips");
            render();
        }
        if (levelPath.filename() == "movement_demo.json")
        {
            const auto walk = [&](int count, bool crouch)
            {
                for (int i = 0; i < count; ++i)
                    scene.Tick(
                        {.deltaSeconds = static_cast<float>(Eugenix::SceneSimulation::TickSeconds),
                         .camera = {.moveForward = 1, .crouchHeld = crouch}});
            };
            const auto playerBounds = [&]
            {
                std::vector<Eugenix::DebugBox> boxes;
                scene.CollectDebugBoxes(boxes);
                const auto found = std::ranges::find(
                    boxes, Eugenix::DebugBoxKind::Player, &Eugenix::DebugBox::kind);
                if (found == boxes.end())
                    throw std::runtime_error("Movement demo has no player collider");
                return *found;
            };
            walk(120, false);
            const auto entrance = playerBounds();
            if (entrance.minimum[1] < 0.48f || entrance.minimum[2] < -0.65f)
                throw std::runtime_error(
                    "Movement demo did not stop under the lintel after the steps");
            render();
            walk(40, true);
            render();
            const auto inside = playerBounds();
            if (inside.maximum[2] > -0.65f || inside.maximum[1] >= 1.72f)
                throw std::runtime_error(
                    "Movement demo did not render a crouched player inside the tunnel");
        }
        if (levelPath.filename() == "door_demo.json")
        {
            const auto snapshot = inspection->InspectLevel();
            const auto hasLink = [&](const char* from,
                                     const char* to,
                                     const char* output,
                                     const char* input,
                                     float delay)
            {
                return std::ranges::any_of(
                    snapshot.connections,
                    [&](const auto& edge)
                    {
                        return snapshot.entities.at(edge.source).name == from &&
                               snapshot.entities.at(edge.target).name == to &&
                               edge.output == output && edge.input == input &&
                               edge.delaySeconds == delay;
                    });
            };
            if (snapshot.entities.size() != 5 ||
                !hasLink("floor_plate", "lift_gate", "OnEndTouch", "close", 0.0f) ||
                !hasLink("wall_button", "gate_relay", "onUse", "trigger", 0.0f) ||
                !hasLink("gate_relay", "lift_gate", "onTrigger", "toggle", 0.5f))
                throw std::runtime_error("Door demo inspection is missing entities or I/O links");
            if (!viewport->GetSelectionBounds("wall_button"))
                throw std::runtime_error("The viewport interface is missing the button bounds");
            const auto doorPosition = [&]
            {
                const auto level = inspection->InspectLevel();
                const auto door = std::ranges::find(
                    level.entities, "lift_gate", &Eugenix::InspectionEntity::name);
                if (door == level.entities.end() || !door->transform)
                    throw std::runtime_error("Inspector has no door transform");
                return door->transform->position;
            };
            const auto closedPosition = doorPosition();
            const auto doorBottom = [&]
            {
                std::vector<Eugenix::DebugBox> boxes;
                scene.CollectDebugBoxes(boxes);
                for (const auto& box : boxes)
                    if (box.kind == Eugenix::DebugBoxKind::Door)
                        return box.minimum[1];
                throw std::runtime_error("Door demo has no door collider");
            };
            const auto closed = doorBottom();
            Eugenix::SceneTickInput step{
                .deltaSeconds = static_cast<float>(Eugenix::SceneSimulation::TickSeconds)};
            // Обходим плиту справа, чтобы открыть дверь именно кнопкой и реле.
            step.camera.moveRight = 1;
            for (int i = 0; i < 24; ++i)
                scene.Tick(step);
            step.camera = {.moveForward = 1};
            for (int i = 0; i < 54; ++i)
                scene.Tick(step);
            step.camera = {.usePressed = true};
            scene.Tick(step);
            const auto ray = scene.GetDebugUseRay();
            if (!ray || ray->result != Eugenix::DebugRayResult::Button)
                throw std::runtime_error("Door demo Use ray did not hit the button");
            step.camera = {};
            for (int i = 0; i < 15; ++i)
                scene.Tick(step);
            const auto savedView = scene.GetFrame({320, 240}).camera.view;
            const auto save = std::filesystem::current_path() / "Testing" / "door-session.json";
            if (!session->SaveSession(save) || !scene.Reload(systems, renderer))
                throw std::runtime_error("Could not save and reset the running level");
            session->LoadSession(save, systems, renderer);
            if (scene.GetFrame({320, 240}).camera.view != savedView)
                throw std::runtime_error("The game module did not restore the player's view");
            for (int i = 0; i < 14; ++i)
                scene.Tick(step);
            if (doorBottom() != closed)
                throw std::runtime_error("Door moved before the restored relay delay elapsed");
            for (int i = 0; i < 300; ++i)
                scene.Tick(step);
            if (doorBottom() - closed < 2.5f || doorPosition()[1] - closedPosition[1] < 2.5f)
                throw std::runtime_error(
                    "Door did not open exactly once after restoring the session");

            console.SetOpen(true);
            tools.SetInspectorOpen(true);
            console.Execute("colliders on");
            console.Execute("use_ray on");
            render();
            console.Execute("reload");
            if (!console.TakeReloadRequest() || !scene.Reload(systems, renderer))
                throw std::runtime_error("Door demo reload was not executed");
            if (scene.GetDebugUseRay() || doorBottom() != closed ||
                doorPosition() != closedPosition || scene.GetFrame({320, 240}).camera.view != spawn)
                throw std::runtime_error("Door demo reload did not restore the initial state");

            constexpr std::size_t motor = 0;
            if (!audio || !audio->HasOutput() || audio->IsPlaying(motor))
                throw std::runtime_error("Door demo motor must start silent");
            const auto advance = [&](int count, int forward = 0)
            {
                step.camera = {.moveForward = forward};
                for (int i = 0; i < count; ++i)
                    scene.Tick(step);
            };
            // Стоим на плите до полного открытия, затем останавливаемся под дверью.
            advance(48, 1);
            if (!audio->IsPlaying(motor))
                throw std::runtime_error("SDL motor did not start during opening");
            advance(156);
            const auto open = doorBottom();
            if (open - closed < 2.5f || audio->IsPlaying(motor))
                throw std::runtime_error("SDL motor did not stop at the open endpoint");
            advance(51, 1);
            if (doorBottom() >= open || !audio->IsPlaying(motor))
                throw std::runtime_error("Leaving the plate did not start closing and the motor");
            advance(90);
            const auto blocked = doorBottom();
            if (blocked <= closed || audio->IsPlaying(motor))
                throw std::runtime_error("Door did not block and stop the SDL motor");
            render();
            if (doorBottom() != blocked)
                throw std::runtime_error("Door moved while the player blocked it");
            advance(21, 1);
            if (doorBottom() >= blocked || !audio->IsPlaying(motor))
                throw std::runtime_error("Door and SDL motor did not resume after clearance");
            advance(150);
            if (doorBottom() != closed || audio->IsPlaying(motor))
                throw std::runtime_error("SDL motor did not stop at the closed endpoint");
            render();
        }
        else if (levelPath.filename() == "transition_start.json")
        {
            constexpr std::size_t click = 0;
            constexpr std::size_t motor = 1;
            constexpr std::size_t hum = 2;
            const auto* definition = entityClasses->GetEntityClass("exit_portal");
            if (!definition || definition->type != "trigger_changelevel" ||
                entityClasses->GetEntityProperties("exit_portal") !=
                    std::vector<std::string>{"transition_exit.json"})
                throw std::runtime_error("The game module did not register the transition trigger");
            if (!audio || !audio->HasOutput() || audio->IsPlaying(click) ||
                audio->IsPlaying(motor) || !audio->IsPlaying(hum))
                throw std::runtime_error("Expected only the hall ambience on the first map");

            scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
            scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
            scene.Tick({.camera = {.usePressed = true}});
            const auto ray = scene.GetDebugUseRay();
            if (!ray || ray->result != Eugenix::DebugRayResult::Button ||
                transition->ApplyPendingLevelChange(systems, renderer))
                throw std::runtime_error("Expected the button to open the gate before transition");
            if (!audio->IsPlaying(click) || audio->IsPlaying(motor))
                throw std::runtime_error("The button must click immediately and queue the motor");
            scene.Tick({.deltaSeconds = 0.49f});
            if (audio->IsPlaying(motor))
                throw std::runtime_error("The motor started before the relay delay elapsed");
            scene.Tick({.deltaSeconds = 0.02f});
            if (!audio->IsPlaying(motor))
                throw std::runtime_error("The relay did not start the door motor after its delay");
            scene.Tick({.deltaSeconds = 3.0f});
            scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = -1}});
            scene.Tick({.deltaSeconds = 1.5f, .camera = {.moveForward = 1}});
            if (!audio->IsPlaying(hum) || !transition->ApplyPendingLevelChange(systems, renderer))
                throw std::runtime_error("Walking through the portal did not load the next level");
            if (audio->IsPlaying(click) || audio->IsPlaying(motor) || audio->IsPlaying(hum))
                throw std::runtime_error("Level transition did not clear the first map's audio");
            const auto destination = inspection->InspectLevel();
            if (destination.entities.size() != 1 || destination.entities[0].name != "arrival" ||
                scene.GetFrame({320, 240}).camera.view == spawn ||
                transition->ApplyPendingLevelChange(systems, renderer))
                throw std::runtime_error("The next level must start at its own spawn");
            render();
            if (!scene.Reload(systems, renderer) ||
                inspection->InspectLevel().entities.front().name != "arrival")
                throw std::runtime_error("Reload did not use the destination level");
        }

        auto* window = static_cast<Eugenix::SDLPlatform&>(platform).GetWindow();
        if (!SDL_SetWindowSize(window, 480, 280) || !SDL_SyncWindow(window))
            throw std::runtime_error(SDL_GetError());
        const auto extent = platform.GetFramebufferSize();
        if (extent.width != 480 || extent.height != 280)
            throw std::runtime_error("Scene demo window did not resize");
        render();
    }
} // namespace

int main(int argc, char** argv)
{
    const bool demo = argc == 2 && std::string_view(argv[1]) == "--cube";
    const bool level = argc == 3 && std::string_view(argv[1]) == "--level";
    if (demo || level)
    {
        try
        {
            RunSceneDemo(level ? std::filesystem::path(argv[2]) : std::filesystem::path{});
            return 0;
        }
        catch (const std::exception& error)
        {
            std::cerr << error.what() << '\n';
            return 1;
        }
    }
    if (!SDL_Init(SDL_INIT_VIDEO))
    {
        std::cerr << SDL_GetError() << '\n';
        return 1;
    }
    SDL_Window* window =
        SDL_CreateWindow("Vulkan smoke test",
                         320,
                         240,
                         SDL_WINDOW_VULKAN | SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE);
    if (!window)
    {
        std::cerr << SDL_GetError() << '\n';
        SDL_Quit();
        return 1;
    }
    int result = 0;
    try
    {
        auto context = Eugenix::Vulkan::CreateContext(window);
        auto vertex = context.device->CreateShader(
            {Eugenix::RHI::ShaderStage::Vertex, Eugenix::Shaders::triangle_vert});
        auto fragment = context.device->CreateShader(
            {Eugenix::RHI::ShaderStage::Fragment, Eugenix::Shaders::triangle_frag});
        const auto byteCount = sizeof(Eugenix::TriangleVertices);
        auto vertexBuffer = context.device->CreateBuffer(
            {byteCount,
             Eugenix::RHI::BufferUsage::Vertex | Eugenix::RHI::BufferUsage::TransferDst |
                 Eugenix::RHI::BufferUsage::TransferSrc,
             Eugenix::RHI::MemoryUsage::GPUOnly,
             "GPU vertex buffer"});
        auto staging = context.device->CreateBuffer({byteCount,
                                                     Eugenix::RHI::BufferUsage::TransferSrc,
                                                     Eugenix::RHI::MemoryUsage::CPUToGPU,
                                                     "Staging buffer"});
        auto readback = context.device->CreateBuffer({byteCount,
                                                      Eugenix::RHI::BufferUsage::TransferDst,
                                                      Eugenix::RHI::MemoryUsage::GPUToCPU,
                                                      "Readback buffer"});
        std::memcpy(staging->Map(), Eugenix::TriangleVertices.data(), byteCount);
        staging->Flush(0, byteCount);
        bool rejected = false;
        try
        {
            staging->Flush(byteCount, 1);
        }
        catch (const std::out_of_range&)
        {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("Out-of-bounds flush was accepted");
        staging->Unmap();
        rejected = false;
        try
        {
            staging->Flush(0, 1);
        }
        catch (const std::out_of_range&)
        {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("Flush of an unmapped buffer was accepted");
        rejected = false;
        try
        {
            (void)vertexBuffer->Map();
        }
        catch (const std::logic_error&)
        {
            rejected = true;
        }
        if (!rejected)
            throw std::runtime_error("GPU-only buffer map was accepted");
        struct IndexTestBuffers
        {
            std::unique_ptr<Eugenix::RHI::Buffer> gpu;
            std::unique_ptr<Eugenix::RHI::Buffer> staging;
            std::unique_ptr<Eugenix::RHI::Buffer> readback;
        };
        const std::array<std::uint16_t, 4> indices16 = {999, 1, 2, 3};
        const std::array<std::uint32_t, 4> indices32 = {999, 0, 1, 2};
        auto createIndexBuffers = [&](std::span<const std::byte> bytes)
        {
            IndexTestBuffers buffers;
            buffers.gpu = context.device->CreateBuffer({bytes.size(),
                                                        Eugenix::RHI::BufferUsage::Index |
                                                            Eugenix::RHI::BufferUsage::TransferDst |
                                                            Eugenix::RHI::BufferUsage::TransferSrc,
                                                        Eugenix::RHI::MemoryUsage::GPUOnly,
                                                        "Test indices"});
            buffers.staging = context.device->CreateBuffer({bytes.size(),
                                                            Eugenix::RHI::BufferUsage::TransferSrc,
                                                            Eugenix::RHI::MemoryUsage::CPUToGPU,
                                                            "Index staging"});
            buffers.readback = context.device->CreateBuffer({bytes.size(),
                                                             Eugenix::RHI::BufferUsage::TransferDst,
                                                             Eugenix::RHI::MemoryUsage::GPUToCPU,
                                                             "Index readback"});
            std::memcpy(buffers.staging->Map(), bytes.data(), bytes.size());
            buffers.staging->Flush(0, bytes.size());
            buffers.staging->Unmap();
            return buffers;
        };
        auto index16 = createIndexBuffers(std::as_bytes(std::span(indices16)));
        auto index32 = createIndexBuffers(std::as_bytes(std::span(indices32)));
        const char* basePath = SDL_GetBasePath();
        if (!basePath)
            throw std::runtime_error(SDL_GetError());
        const auto image = Eugenix::LoadImage(
            std::filesystem::path(std::u8string(basePath, basePath + std::strlen(basePath))) /
            "Assets" / "checker.png");
        if (image.extent.width != 130 || image.extent.height != 98)
            throw std::runtime_error("Image loader did not preserve the fixture dimensions");

        const auto mipLevels = Eugenix::RHI::GetMipLevelCount(image.extent);
        if (mipLevels != 8)
            throw std::runtime_error("Expected eight mip levels for the NPOT fixture");
        auto texture =
            context.device->CreateTexture({.extent = image.extent,
                                           .format = Eugenix::RHI::Format::RGBA8_SRGB,
                                           .debugName = "Smoke texture",
                                           .usage = Eugenix::RHI::TextureUsage::Sampled |
                                                    Eugenix::RHI::TextureUsage::TransferDst |
                                                    Eugenix::RHI::TextureUsage::TransferSrc,
                                           .mipLevels = mipLevels});
        auto textureStaging = context.device->CreateBuffer({image.pixels.size(),
                                                            Eugenix::RHI::BufferUsage::TransferSrc,
                                                            Eugenix::RHI::MemoryUsage::CPUToGPU,
                                                            "Texture upload"});
        std::vector<std::size_t> mipOffsets(mipLevels + 1);
        for (std::uint32_t level = 0; level < mipLevels; ++level)
        {
            const auto extent = Eugenix::RHI::GetMipExtent(image.extent, level);
            mipOffsets[level + 1] = mipOffsets[level] + extent.width * extent.height * 4;
        }
        auto textureReadback = context.device->CreateBuffer({mipOffsets.back(),
                                                             Eugenix::RHI::BufferUsage::TransferDst,
                                                             Eugenix::RHI::MemoryUsage::GPUToCPU,
                                                             "Texture readback"});
        std::memcpy(textureStaging->Map(), image.pixels.data(), image.pixels.size());
        textureStaging->Flush(0, image.pixels.size());
        textureStaging->Unmap();
        auto sampler =
            context.device->CreateSampler({.addressMode = Eugenix::RHI::AddressMode::ClampToEdge,
                                           .mipFilter = Eugenix::RHI::Filter::Linear,
                                           .maxLod = static_cast<float>(mipLevels - 1)});
        auto textureLayout = context.device->CreateBindingLayout({0});
        auto textureBindings =
            context.device->CreateBindingSet({textureLayout.get(), texture.get(), sampler.get()});
        auto otherLayout = context.device->CreateBindingLayout({0});
        auto otherBindings =
            context.device->CreateBindingSet({otherLayout.get(), texture.get(), sampler.get()});
        auto transferOnly =
            context.device->CreateTexture({{2, 2},
                                           Eugenix::RHI::Format::RGBA8_UNorm,
                                           "Transfer-only image",
                                           Eugenix::RHI::TextureUsage::TransferDst});
        transferOnly.reset();
        sampler.reset(); // The binding set retains the native sampler.
        std::unique_ptr<Eugenix::RHI::GraphicsPipeline> pipeline;
        Eugenix::RHI::Format pipelineFormat = Eugenix::RHI::Format::Undefined;
        bool uploadPending = true;
        auto render = [&](bool releaseOnLastFrame)
        {
            for (int i = 0; i < 8; ++i)
            {
                SDL_PumpEvents();
                auto* frame = context.device->BeginFrame(*context.swapchain);
                if (!frame)
                    throw std::runtime_error("Frame was skipped unexpectedly");
                const auto format = frame->backbuffer->GetDesc().format;
                if (!pipeline || pipelineFormat != format)
                {
                    if (pipeline)
                        context.device->WaitIdle();
                    pipeline =
                        context.device->CreateGraphicsPipeline(Eugenix::MakeTrianglePipelineDesc(
                            *vertex, *fragment, format, *textureLayout));
                    pipelineFormat = format;
                }
                if (uploadPending)
                {
                    bool invalidCopyRejected = false;
                    try
                    {
                        frame->commands->CopyBuffer(*staging, *vertexBuffer, byteCount + 1);
                    }
                    catch (const std::invalid_argument&)
                    {
                        invalidCopyRejected = true;
                    }
                    if (!invalidCopyRejected)
                        throw std::runtime_error("Out-of-bounds copy was accepted");
                    frame->commands->CopyBuffer(*staging, *vertexBuffer, byteCount);
                    staging.reset();            // The recorded copy retains the native buffer.
                    context.device->WaitIdle(); // A recording frame must keep its resources.
                    frame->commands->Barrier({vertexBuffer.get(),
                                              Eugenix::RHI::ResourceState::CopyDestination,
                                              Eugenix::RHI::ResourceState::CopySource});
                    frame->commands->CopyBuffer(*vertexBuffer, *readback, byteCount);
                    frame->commands->Barrier({vertexBuffer.get(),
                                              Eugenix::RHI::ResourceState::CopyDestination,
                                              Eugenix::RHI::ResourceState::VertexBuffer});
                    frame->commands->Barrier({readback.get(),
                                              Eugenix::RHI::ResourceState::CopyDestination,
                                              Eugenix::RHI::ResourceState::HostRead});
                    auto uploadIndex = [&](IndexTestBuffers& indices, std::size_t size)
                    {
                        frame->commands->CopyBuffer(*indices.staging, *indices.gpu, size);
                        indices.staging.reset();
                        frame->commands->Barrier({indices.gpu.get(),
                                                  Eugenix::RHI::ResourceState::CopyDestination,
                                                  Eugenix::RHI::ResourceState::CopySource});
                        frame->commands->CopyBuffer(*indices.gpu, *indices.readback, size);
                        frame->commands->Barrier({indices.gpu.get(),
                                                  Eugenix::RHI::ResourceState::CopyDestination,
                                                  Eugenix::RHI::ResourceState::IndexBuffer});
                        frame->commands->Barrier({indices.readback.get(),
                                                  Eugenix::RHI::ResourceState::CopyDestination,
                                                  Eugenix::RHI::ResourceState::HostRead});
                    };
                    uploadIndex(index16, sizeof(indices16));
                    uploadIndex(index32, sizeof(indices32));
                    frame->commands->Barrier({texture.get(),
                                              Eugenix::RHI::ResourceState::Undefined,
                                              Eugenix::RHI::ResourceState::CopyDestination});
                    frame->commands->CopyBufferToTexture(*textureStaging, *texture);
                    textureStaging.reset();
                    frame->commands->GenerateMipmaps(*texture);
                    frame->commands->Barrier({texture.get(),
                                              Eugenix::RHI::ResourceState::ShaderResource,
                                              Eugenix::RHI::ResourceState::CopySource});
                    for (std::uint32_t level = 0; level < mipLevels; ++level)
                        frame->commands->CopyTextureToBuffer(
                            *texture, *textureReadback, mipOffsets[level], level);
                    frame->commands->Barrier({textureReadback.get(),
                                              Eugenix::RHI::ResourceState::CopyDestination,
                                              Eugenix::RHI::ResourceState::HostRead});
                    frame->commands->Barrier({texture.get(),
                                              Eugenix::RHI::ResourceState::CopySource,
                                              Eugenix::RHI::ResourceState::ShaderResource});
                    texture.reset(); // The descriptor set retains the image and view.
                }
                frame->commands->Barrier({frame->backbuffer,
                                          Eugenix::RHI::ResourceState::Undefined,
                                          Eugenix::RHI::ResourceState::RenderTarget});
                frame->commands->BeginRendering(*frame->backbuffer, {0.04f, 0.10f, 0.18f, 1.0f});
                frame->commands->SetViewportAndScissor(context.swapchain->GetExtent());
                frame->commands->BindPipeline(*pipeline);
                if (uploadPending || (releaseOnLastFrame && i == 7))
                    pipeline.reset(); // The recorded bind keeps the native pipeline alive.
                bool missingSetRejected = false;
                try
                {
                    frame->commands->Draw(3);
                }
                catch (const std::logic_error& error)
                {
                    missingSetRejected =
                        std::string(error.what()).find("resource sets") != std::string::npos;
                }
                if (!missingSetRejected)
                    throw std::runtime_error("Draw without a resource set was accepted");
                if (otherBindings)
                {
                    bool wrongLayoutRejected = false;
                    try
                    {
                        frame->commands->BindResourceSet(0, *otherBindings);
                    }
                    catch (const std::invalid_argument&)
                    {
                        wrongLayoutRejected = true;
                    }
                    if (!wrongLayoutRejected)
                        throw std::runtime_error("Incompatible resource set was accepted");
                    otherBindings.reset();
                    otherLayout.reset();
                }
                frame->commands->BindResourceSet(0, *textureBindings);
                if (releaseOnLastFrame && i == 7)
                {
                    textureBindings.reset();
                    textureLayout.reset();
                }
                bool missingBufferRejected = false;
                try
                {
                    frame->commands->Draw(3);
                }
                catch (const std::logic_error&)
                {
                    missingBufferRejected = true;
                }
                if (!missingBufferRejected)
                    throw std::runtime_error("Draw without a vertex buffer was accepted");
                frame->commands->BindVertexBuffer(0, *vertexBuffer);
                bool missingIndexRejected = false;
                try
                {
                    frame->commands->DrawIndexed(3);
                }
                catch (const std::logic_error&)
                {
                    missingIndexRejected = true;
                }
                if (!missingIndexRejected)
                    throw std::runtime_error("DrawIndexed without an index buffer was accepted");
                bool invalidBindingRejected = false;
                try
                {
                    frame->commands->BindIndexBuffer(
                        *index16.gpu, Eugenix::RHI::IndexType::UInt16, 1);
                }
                catch (const std::invalid_argument&)
                {
                    invalidBindingRejected = true;
                }
                if (!invalidBindingRejected)
                    throw std::runtime_error("Misaligned index buffer offset was accepted");
                invalidBindingRejected = false;
                try
                {
                    frame->commands->BindIndexBuffer(*vertexBuffer,
                                                     Eugenix::RHI::IndexType::UInt32);
                }
                catch (const std::invalid_argument&)
                {
                    invalidBindingRejected = true;
                }
                if (!invalidBindingRejected)
                    throw std::runtime_error("Buffer without index usage was accepted");
                frame->commands->BindIndexBuffer(*index16.gpu, Eugenix::RHI::IndexType::UInt16, 2);
                bool invalidRangeRejected = false;
                try
                {
                    frame->commands->DrawIndexed(4);
                }
                catch (const std::out_of_range&)
                {
                    invalidRangeRejected = true;
                }
                if (!invalidRangeRejected)
                    throw std::runtime_error("Out-of-bounds index draw was accepted");
                frame->commands->DrawIndexed(3, 0, -1);
                frame->commands->BindIndexBuffer(*index32.gpu, Eugenix::RHI::IndexType::UInt32);
                if (releaseOnLastFrame && i == 7)
                {
                    vertexBuffer.reset();
                    index16.gpu.reset();
                    index32.gpu.reset();
                }
                frame->commands->DrawIndexed(3, 1);
                frame->commands->EndRendering();
                frame->commands->Barrier({frame->backbuffer,
                                          Eugenix::RHI::ResourceState::RenderTarget,
                                          Eugenix::RHI::ResourceState::Present});
                context.device->EndFrame(*context.swapchain, *frame);
                if (uploadPending)
                {
                    context.device->WaitIdle();
                    const auto* bytes = readback->Map();
                    readback->Invalidate(0, byteCount);
                    if (std::memcmp(bytes, Eugenix::TriangleVertices.data(), byteCount) != 0)
                        throw std::runtime_error("Staging copy did not preserve vertex data");
                    readback->Unmap();
                    readback.reset();
                    auto checkIndices =
                        [](IndexTestBuffers& buffers, std::span<const std::byte> expected)
                    {
                        const void* actual = buffers.readback->Map();
                        buffers.readback->Invalidate(0, expected.size());
                        if (std::memcmp(actual, expected.data(), expected.size()) != 0)
                            throw std::runtime_error("Index staging copy did not preserve data");
                        buffers.readback->Unmap();
                        buffers.readback.reset();
                    };
                    checkIndices(index16, std::as_bytes(std::span(indices16)));
                    checkIndices(index32, std::as_bytes(std::span(indices32)));
                    const auto* textureData =
                        static_cast<const std::uint8_t*>(textureReadback->Map());
                    textureReadback->Invalidate(0, mipOffsets.back());
                    if (std::memcmp(textureData, image.pixels.data(), image.pixels.size()) != 0)
                        throw std::runtime_error(
                            "Texture staging copy did not preserve the base level");
                    for (std::size_t i = mipOffsets[1]; i < mipOffsets.back(); i += 4)
                    {
                        // The fixture has constant blue and alpha channels at every position.
                        if (textureData[i + 2] < 158 || textureData[i + 2] > 162 ||
                            textureData[i + 3] != 255)
                            throw std::runtime_error(
                                "Generated mip contains unexpected pixel data");
                    }
                    const auto last = mipOffsets[mipLevels - 1];
                    if (textureData[last] <= 25 || textureData[last] >= 245)
                        throw std::runtime_error("Last mip did not blend the two checker colors");
                    textureReadback->Unmap();
                    textureReadback.reset();
                    uploadPending = false;
                }
            }
        };
        render(false);
        if (!SDL_SetWindowSize(window, 480, 360) || !SDL_SyncWindow(window))
            throw std::runtime_error(SDL_GetError());
        render(true);
        const auto extent = context.swapchain->GetExtent();
        int width = 0;
        int height = 0;
        if (!SDL_GetWindowSizeInPixels(window, &width, &height) ||
            extent.width != static_cast<unsigned>(width) ||
            extent.height != static_cast<unsigned>(height))
            throw std::runtime_error("Swapchain extent did not follow window resize");
        // The device destructor waits and releases the last pending frame.
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    SDL_DestroyWindow(window);
    SDL_Quit();
    return result;
}
