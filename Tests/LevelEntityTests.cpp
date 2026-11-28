#include "Core/SystemRegistry.hpp"
#include "Scene/LevelScene.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace
{
    using namespace Eugenix;

    void Check(bool condition, const char* message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void TestDoor(const std::filesystem::path& path)
    {
        const auto level = LoadLevel(path);
        Check(level.doors.size() == 1 && level.triggers.size() == 1 && level.camera.position,
              "Demo entities were not loaded");
        const auto& door = level.doors.front();
        const auto& trigger = level.triggers.front();
        Check(trigger.targetDoor == 0 && door.instanceCount > 1,
              "Trigger must target the multipart door");

        SystemRegistry systems;
        auto& scene = systems.Register<IScene, LevelScene>(path);
        Check(systems.Initialize(), "Level initialization failed");
        SceneFrameInput input{.extent = {640, 480}, .deltaSeconds = 0.1f};
        auto frame = scene.Update(input);
        const auto doorY = [&]
        { return frame.instances[door.firstInstance].transform.position[1]; };
        const auto& [x, y, z] = *level.camera.position;
        const auto& view = frame.camera.view;
        for (std::size_t axis = 0; axis < 3; ++axis)
            Check(std::abs(view[axis] * x + view[4 + axis] * y + view[8 + axis] * z +
                           view[12 + axis]) < 1e-5f,
                  "Camera must start at the selected spawn");

        input.camera.mode = CameraMode::Orbit;
        input.camera.orbitHorizontal = 1;
        for (int i = 0; i < 10; ++i)
            frame = scene.Update(input);
        Check(doorY() == door.closedPosition[1], "Door opened in orbit mode");

        input.camera.mode = CameraMode::Free;
        input.camera.moveForward = 1;
        for (int i = 0; i < 5; ++i)
            frame = scene.Update(input);
        Check(doorY() == door.closedPosition[1], "Door opened before reaching the plate");

        // Один длинный кадр пересекает триггер насквозь. Дверь движется только после входа.
        input.deltaSeconds = 1.0f;
        frame = scene.Update(input);
        const float entryTime = (z - trigger.maximum[2]) / (3.0f * std::cos(level.camera.pitch));
        const float progress = (1.5f - entryTime) / door.openSeconds;
        const float eased = progress * progress * (3.0f - 2.0f * progress);
        const float expected = std::lerp(door.closedPosition[1], door.openPosition[1], eased);
        Check(std::abs(doorY() - expected) < 1e-4f,
              "Swept trigger did not start the door at the time of entry");
        for (std::size_t index = door.firstInstance;
             index < door.firstInstance + door.instanceCount;
             ++index)
        {
            Check(frame.instances[index].transform.position[1] == doorY() &&
                      frame.instances[index].nodeMatrix == level.instances[index].nodeMatrix,
                  "Door parts must keep their local transforms and move together");
        }

        input.deltaSeconds = 0.1f;
        input.camera.moveForward = -1;
        for (int i = 0; i < 16; ++i)
            frame = scene.Update(input);
        Check(doorY() == door.openPosition[1], "Door must stay open after leaving the trigger");
    }

    void ExpectLevelError(const std::filesystem::path& path,
                          std::string_view entities,
                          std::string_view expected)
    {
        {
            std::ofstream file(path);
            file << R"({"version":1,"camera":{"position":[0,0,0]},"models":[],"entities":)"
                 << entities << '}';
            Check(file.good(), "Could not write invalid level fixture");
        }
        try
        {
            (void)LoadLevel(path);
        }
        catch (const std::runtime_error& error)
        {
            if (std::string_view(error.what()).find(expected) != std::string_view::npos)
                return;
            throw;
        }
        throw std::runtime_error("Invalid entity declaration was accepted");
    }

    void TestNamedTarget(const std::filesystem::path& demo, const std::filesystem::path& path)
    {
        const auto utf8 =
            std::filesystem::absolute(demo.parent_path() / "door_panel.gltf").generic_u8string();
        const std::string model(utf8.begin(), utf8.end());
        {
            std::ofstream file(path);
            file << R"({"version":1,"camera":{"spawn":"start"},"models":[],"entities":[
                {"type":"spawn","name":"start","position":[0,0,0]},
                {"type":"trigger","name":"plate","position":[0,0,0],"halfExtent":[1,1,1],
                 "onEnter":{"target":"right","input":"open"}},
                {"type":"door","name":"left","openOffset":[0,1,0],"model":{"path":)"
                 << std::quoted(model) << R"(,"position":[-2,0,0]}},
                {"type":"door","name":"right","openOffset":[0,1,0],"model":{"path":)"
                 << std::quoted(model) << R"(,"position":[2,0,0]}}]})";
            Check(file.good(), "Could not write named target fixture");
        }
        const auto level = LoadLevel(path);
        Check(level.doors.size() == 2 && level.triggers.size() == 1 &&
                  level.triggers.front().targetDoor == 1,
              "Event must resolve the named door even when it is not the first door");
        const auto left = level.doors.front().firstInstance;
        const auto right = level.doors.back().firstInstance;
        Check(level.instances[left].mesh == level.instances[right].mesh &&
                  level.instances[left].material == level.instances[right].material,
              "Door models must share imported resources");

        SystemRegistry systems;
        auto& scene = systems.Register<IScene, LevelScene>(path);
        Check(systems.Initialize(), "Named target level initialization failed");
        const auto frame = scene.Update({.extent = {640, 480}, .deltaSeconds = 0.5f});
        Check(frame.instances[left].transform.position[1] == 0.0f &&
                  frame.instances[right].transform.position[1] == 0.5f,
              "A spawn inside the trigger must open only the named door");
    }
} // namespace

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 3, "Expected a demo level and a fixture directory");
        TestDoor(argv[1]);
        const auto directory = std::filesystem::path(argv[2]);
        std::filesystem::create_directories(directory);
        TestNamedTarget(argv[1], directory / "two_doors.json");
        ExpectLevelError(directory / "duplicate.json",
                         R"([{"type":"spawn","name":"A","position":[0,0,0]},
                             {"type":"spawn","name":"A","position":[1,0,0]}])",
                         "Duplicate entity name");
        ExpectLevelError(directory / "missing_target.json",
                         R"([{"type":"trigger","name":"plate","position":[0,0,0],
                              "halfExtent":[1,1,1],"onEnter":{"target":"missing","input":"open"}}])",
                         "onEnter.target does not refer to a door");
        ExpectLevelError(directory / "invalid_bounds.json",
                         R"([{"type":"trigger","name":"plate","position":[0,0,0],
                              "halfExtent":[1,0,1],"onEnter":{"target":"missing","input":"open"}}])",
                         "halfExtent components must be positive");
        std::cout << "Level entity tests passed\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
