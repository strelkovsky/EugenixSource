#include "Audio/SpatialMixer.hpp"
#include "Core/SceneSimulation.hpp"
#include "Core/SystemRegistry.hpp"
#include "FileSystem/FileIO.hpp"
#include "Graphics/NullRenderer.hpp"
#include "Graphics/TransformMatrix.hpp"
#include "Scene/LevelScene.hpp"
#include "EntityClasses.hpp"
#include <nlohmann/json.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace
{
    using namespace Eugenix;

    void Check(bool condition, const char* message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    SceneFrame Step(IScene& scene, const SceneTickInput& input)
    {
        scene.Tick(input);
        return scene.GetFrame({640, 480});
    }

    std::array<float, 3> EyePosition(const SceneCamera& camera)
    {
        std::array<float, 3> eye;
        const auto& view = camera.view;
        for (std::size_t axis = 0; axis < eye.size(); ++axis)
            eye[axis] = -(view[4 * axis] * view[12] + view[4 * axis + 1] * view[13] +
                          view[4 * axis + 2] * view[14]);
        return eye;
    }

    void TestDoor(const std::filesystem::path& path)
    {
        const auto level = LoadLevel(path);
        Check(level.doors.size() == 1 && level.triggers.size() == 1 && level.camera.position &&
                  level.player,
              "Demo entities were not loaded");
        const auto& door = level.doors.front();
        const auto& trigger = level.triggers.front();
        const auto enter = EntityOutputs(level, trigger.entityIndex, "onEnter");
        const auto leave = EntityOutputs(level, trigger.entityIndex, EndTouchOutput);
        Check(enter.size() == 1 && enter.front().target.kind == LevelTargetKind::Door &&
                  enter.front().target.index == 0 && leave.size() == 1 &&
                  leave.front().input == "close" && door.instanceCount > 1,
              "Trigger must target the multipart door");

        SystemRegistry systems;
        auto& scene = systems.Register<IScene, LevelScene>(path);
        Check(systems.Initialize(), "Level initialization failed");
        SceneTickInput input;
        auto frame = scene.GetFrame({640, 480});
        const auto doorY = [&]
        { return frame.instances[door.firstInstance].transform.position[1]; };
        const auto& [x, y, z] = *level.camera.position;
        const auto& view = frame.camera.view;
        for (std::size_t axis = 0; axis < 3; ++axis)
            Check(std::abs(view[axis] * x + view[4 + axis] * y + view[8 + axis] * z +
                           view[12 + axis]) < 1e-5f,
                  "Camera must start at the selected spawn");

        input.deltaSeconds = 0.1f;
        input.camera.mode = CameraMode::Orbit;
        input.camera.orbitHorizontal = 1;
        for (int i = 0; i < 10; ++i)
            frame = Step(scene, input);
        Check(doorY() == door.closedPosition[1], "Door opened in orbit mode");

        input.camera.mode = CameraMode::Free;
        input.camera.moveForward = 1;
        for (int i = 0; i < 5; ++i)
            frame = Step(scene, input);
        Check(doorY() == door.closedPosition[1], "Door opened before reaching the plate");

        // Один тик пересекает плиту насквозь. Открытие и закрытие начинаются на её границах.
        const float before = EyePosition(frame.camera)[2];
        input.deltaSeconds = 0.55f;
        frame = Step(scene, input);
        const float after = EyePosition(frame.camera)[2];
        Check(before > trigger.bounds.maximum[2] && after < trigger.bounds.minimum[2],
              "The test movement did not cross the entire plate in one tick");
        const float secondsPerUnit = input.deltaSeconds / (before - after);
        const float timeOnPlate =
            (trigger.bounds.maximum[2] - trigger.bounds.minimum[2]) * secondsPerUnit;
        const float timeAfterPlate = (trigger.bounds.minimum[2] - after) * secondsPerUnit;
        const float progress = (timeOnPlate - timeAfterPlate) / door.openSeconds;
        const float eased = progress * progress * (3.0f - 2.0f * progress);
        const float expected = std::lerp(door.closedPosition[1], door.openPosition[1], eased);
        Check(std::abs(doorY() - expected) < 1e-4f,
              "Swept trigger did not open and close the door at the crossing times");
        for (std::size_t index = door.firstInstance;
             index < door.firstInstance + door.instanceCount;
             ++index)
        {
            Check(frame.instances[index].transform.position[1] == doorY() &&
                      frame.instances[index].nodeMatrix == level.instances[index].nodeMatrix,
                  "Door parts must keep their local transforms and move together");
        }

        input.deltaSeconds = 0.1f;
        input.camera.moveForward = 0;
        for (int i = 0; i < 5; ++i)
            frame = Step(scene, input);
        Check(doorY() == door.closedPosition[1], "Door did not close after leaving the trigger");
    }

    void TestCollisionQueries()
    {
        CollisionWorld world;
        const auto button =
            world.AddCollider({{1, 0, 0}, {1.25f, 1, 1}}, CollisionLayer::Interactable);
        const auto wall = world.AddCollider({{1, 0, 0}, {1.02f, 1, 1}}, CollisionLayer::Solid);
        const auto farther = world.AddCollider({{2, 0, 0}, {3, 1, 1}}, CollisionLayer::Solid);
        const auto player = world.AddCollider({{0, 0, 0}, {0.5f, 1, 1}}, CollisionLayer::Character);
        constexpr std::array start{0.0f, 0.5f, 0.5f};
        constexpr std::array end{4.0f, 0.5f, 0.5f};
        const auto use =
            world.TraceRay(start, end, CollisionLayer::Solid | CollisionLayer::Interactable);
        Check(use && use->collider == button && use->fraction == 0.25,
              "A coplanar button must win the tie with a solid wall");
        const auto solid = world.TraceRay(start, end, CollisionLayer::Solid);
        Check(solid && solid->collider == wall && solid->fraction == 0.25,
              "Ray must return the nearest eligible collider");
        constexpr AxisAlignedBox hull{{0, 0, 0}, {0.5f, 1, 1}};
        const auto sweep = world.SweepBox(hull, {4, 0, 0}, CollisionLayer::Solid);
        Check(sweep && sweep->collider == wall && sweep->fraction == 0.125 && sweep->axis == 0 &&
                  !sweep->startsOverlapping,
              "Swept box must stop at the front face of a thin wall");
        const auto overlap = world.SweepBox(hull, {}, CollisionLayer::Character);
        Check(overlap && overlap->collider == player && overlap->fraction == 0 &&
                  overlap->startsOverlapping,
              "Zero displacement must report an existing overlap");
        constexpr AxisAlignedBox touching{{0.5f, 0, 0}, {1, 0.5f, 0.5f}};
        Check(!world.SweepBox(touching, {0, 1, 0}, CollisionLayer::Solid) &&
                  !world.SweepBox(touching, {-1, 0, 0}, CollisionLayer::Solid),
              "Side contact must permit sliding and moving away");
        world.SetBounds(wall, {{1, 2, 0}, {1.02f, 3, 1}});
        const auto next = world.TraceRay(start, end, CollisionLayer::Solid);
        Check(next && next->collider == farther && next->fraction == 0.5,
              "Ray must see the updated bounds of a moved collider");
    }

    void TestCharacterMovement()
    {
        constexpr PlayerMovementSettings settings;
        constexpr AxisAlignedBox floor{{-10.0f, -0.3f, -10.0f}, {10.0f, 0.0f, 10.0f}};
        constexpr AxisAlignedBox wall{{-10.0f, 0.0f, -0.025f}, {10.0f, 3.0f, 0.025f}};
        CollisionWorld walls;
        walls.AddCollider(floor, CollisionLayer::Solid);
        walls.AddCollider(wall, CollisionLayer::Solid);
        CharacterMovement player({0.0f, 2.5f, 1.2f}, settings);
        player.Update({}, 0.25f, walls);
        Check(player.GetEyePosition()[1] < 2.5f, "Gravity did not move the player");
        player.Update({}, 0.75f, walls);
        Check(std::abs(player.GetEyePosition()[1] - settings.eyeHeight) < 0.003f,
              "Player did not land on the floor");
        player.Update({.direction = {1.0f, -1.0f}}, 0.8f, walls);
        const auto& feet = player.GetFeetPosition();
        Check(feet[0] > 1.60f &&
                  std::abs(feet[2] - (wall.maximum[2] + settings.halfWidth)) < 0.003f,
              "Player passed through a thin wall or failed to slide along it");

        constexpr AxisAlignedBox step{{-1.0f, 0.0f, -1.0f}, {1.0f, 0.12f, 0.2f}};
        constexpr AxisAlignedBox ceiling{{-2.0f, 1.94f, -2.0f}, {2.0f, 2.1f, 2.0f}};
        CollisionWorld steps;
        steps.AddCollider(floor, CollisionLayer::Solid);
        steps.AddCollider(step, CollisionLayer::Solid);
        steps.AddCollider(ceiling, CollisionLayer::Solid);
        CharacterMovement walker({0.0f, settings.eyeHeight, 1.0f}, settings);
        walker.Update({.direction = {0.0f, -1.0f}}, 0.45f, steps);
        Check(walker.GetFeetPosition()[2] < 0.0f &&
                  std::abs(walker.GetFeetPosition()[1] - step.maximum[1]) < 0.003f,
              "Player could not step onto the pressure plate under a ceiling");
    }

    void TestMovementDemo(const std::filesystem::path& path)
    {
        SystemRegistry systems;
        auto& scene = systems.Register<IScene, LevelScene>(path);
        Check(systems.Initialize(), "Movement demo initialization failed");
        const auto player = [&]
        {
            std::vector<DebugBox> boxes;
            scene.CollectDebugBoxes(boxes);
            const auto found = std::ranges::find(boxes, DebugBoxKind::Player, &DebugBox::kind);
            Check(found != boxes.end(), "Movement demo has no player hull");
            return *found;
        };
        const auto tick = [&](SceneCameraInput camera = {})
        {
            scene.Tick({.deltaSeconds = static_cast<float>(SceneSimulation::TickSeconds),
                        .camera = camera});
        };
        const auto advance = [&](int ticks, SceneCameraInput camera = {})
        {
            for (int i = 0; i < ticks; ++i)
                tick(camera);
            return player();
        };
        constexpr PlayerMovementSettings settings;
        constexpr SceneCameraInput forward{.moveForward = 1};
        constexpr SceneCameraInput crouchForward{.moveForward = 1, .crouchHeld = true};
        const auto spawn = player();
        const auto first = advance(1, forward);
        const auto running = advance(18, forward);
        const auto next = advance(1, forward);
        const float firstStep = spawn.minimum[2] - first.minimum[2];
        const float runningStep = running.minimum[2] - next.minimum[2];
        Check(firstStep > 0.0f && runningStep > firstStep && std::abs(runningStep - 0.05f) < 0.002f,
              "Walking must accelerate gradually to the configured speed");

        const auto coast = advance(1);
        const auto stopped = advance(40);
        Check(coast.minimum[2] < next.minimum[2] && stopped.minimum[2] < coast.minimum[2] &&
                  next.minimum[2] - stopped.minimum[2] < 0.4f &&
                  advance(10).minimum[2] == stopped.minimum[2],
              "Ground friction must stop the player after releasing W");

        tick({.jumpPressed = true});
        Check(player().minimum[1] > 0.02f, "Jump did not lift the player");
        float apex = 0.0f;
        for (int i = 0; i < 60; ++i)
        {
            tick({.jumpPressed = i == 8});
            apex = std::max(apex, player().minimum[1]);
        }
        Check(apex > 0.42f && apex < 0.48f && std::abs(player().minimum[1]) < 0.004f,
              "Jump must reach its apex and land without an extra jump in the air");

        constexpr std::array stepHeights{0.16f, 0.32f, 0.48f};
        std::array<bool, stepHeights.size()> reached{};
        for (int i = 0; i < 120; ++i)
        {
            tick(forward);
            const float feet = player().minimum[1];
            for (std::size_t j = 0; j < stepHeights.size(); ++j)
                reached[j] |= std::abs(feet - stepHeights[j]) < 0.004f;
        }
        const auto entrance = player();
        Check(std::ranges::all_of(reached, [](bool step) { return step; }) &&
                  std::abs(entrance.minimum[2] - (-0.65f)) < 0.004f,
              "The standing player must climb each step and stop at the tunnel entrance");

        advance(30, crouchForward);
        const auto underRoof = advance(1, crouchForward);
        const auto nextCrouched = advance(1, crouchForward);
        const float crouchStep = underRoof.minimum[2] - nextCrouched.minimum[2];
        Check(nextCrouched.minimum[2] < entrance.minimum[2] - 0.6f &&
                  nextCrouched.maximum[1] < 1.72f && std::abs(crouchStep - 0.025f) < 0.002f,
              "The crouched player must pass under the ceiling at reduced speed");
        const auto stillCrouched = advance(10);
        const auto eye = EyePosition(scene.GetFrame({640, 480}).camera);
        Check(stillCrouched.maximum[1] < 1.72f && eye[1] < stillCrouched.maximum[1] &&
                  eye[1] > stillCrouched.minimum[1],
              "Releasing Ctrl under the ceiling must keep the hull and camera crouched");
        tick({.jumpPressed = true});
        float head = 0.0f;
        for (int i = 0; i < 45; ++i)
        {
            head = std::max(head, player().maximum[1]);
            tick();
        }
        Check(head > 1.70f && head <= 1.72f && std::abs(player().minimum[1] - 0.48f) < 0.004f,
              "An upward collision must stop the jump and let the player land");
        const auto beyond = advance(135, forward);
        Check(beyond.maximum[2] < -2.70f &&
                  std::abs(beyond.maximum[1] - beyond.minimum[1] - settings.height) < 0.004f,
              "The player must stand automatically after clearing the ceiling");
        Check(std::abs(beyond.minimum[2] - (-3.88f)) < 0.004f,
              "The tall barrier must block walking");
        tick({.moveForward = 1, .jumpPressed = true});
        Check(advance(70, forward).maximum[2] < -4.12f,
              "The player must jump over the tall barrier");
    }

    void TestWalkThroughGate(const std::filesystem::path& path)
    {
        const auto level = LoadLevel(path);
        Check(level.player && !level.doors.empty() && level.doors.front().collider,
              "Door demo must have a player and a moving collider");
        const auto& door = level.doors.front();
        const auto& player = *level.player;
        const float stopZ = door.collider->maximum[2] + player.halfWidth;
        SystemRegistry systems;
        auto& scene = systems.Register<IScene, LevelScene>(path);
        Check(systems.Initialize(), "Door demo initialization failed");
        SceneTickInput input{.deltaSeconds = 0.05f};
        input.camera.moveForward = 1;
        for (int i = 0; i < 16; ++i)
            scene.Tick(input);
        Check(EyePosition(scene.GetFrame({640, 480}).camera)[1] > player.eyeHeight + 0.10f,
              "Player did not step onto the plate");
        input.camera.moveForward = 0;
        for (int i = 0; i < 52; ++i)
            scene.Tick(input);
        Check(scene.GetFrame({640, 480}).instances[door.firstInstance].transform.position[1] ==
                  door.openPosition[1],
              "Gate did not open while the player stood on the plate");
        input.camera.moveForward = 1;
        for (int i = 0; i < 32; ++i)
        {
            const auto frame = Step(scene, input);
            const auto eye = EyePosition(frame.camera);
            const float lift =
                frame.instances[door.firstInstance].transform.position[1] - door.closedPosition[1];
            if (lift < player.height - 0.01f &&
                eye[2] > door.collider->minimum[2] - player.halfWidth)
                Check(eye[2] >= stopZ - 0.003f, "Player crossed a doorway without clearance");
            if (eye[2] < door.collider->minimum[2] - player.halfWidth)
            {
                Check(std::abs(eye[1] - player.eyeHeight) < 0.003f,
                      "Walking with the camera tilted must keep the player on the floor");
                return;
            }
        }
        throw std::runtime_error("Player could not walk through the opened gate");
    }

    void TestDemoButton(const std::filesystem::path& path)
    {
        const auto level = LoadLevel(path);
        Check(level.buttons.size() == 1 && level.targets.contains("gate_relay"),
              "Demo must have a button and relay");
        const auto& door = level.doors.front();
        const auto button = EntityOutputs(level, level.buttons.front().entityIndex, "onUse");
        const auto relay =
            EntityOutputs(level, level.targets.at("gate_relay").entityIndex, "onTrigger");
        Check(button.size() == 1 && button.front().target.kind == LevelTargetKind::Relay &&
                  button.front().input == "trigger" && relay.size() == 1 &&
                  relay.front().target.kind == LevelTargetKind::Door &&
                  relay.front().target.index == 0 && relay.front().input == "toggle" &&
                  relay.front().delaySeconds == 0.5f,
              "Demo button must toggle the gate through the delayed relay");
        SystemRegistry systems;
        auto& scene = systems.Register<IScene, LevelScene>(path);
        Check(systems.Initialize(), "Door demo initialization failed");
        SceneTickInput input{.deltaSeconds = 0.4f};
        input.camera.moveRight = 1;
        (void)Step(scene, input);

        input.camera.moveRight = 0;
        input.camera.usePressed = true;
        (void)Step(scene, input);
        input.camera.usePressed = false;
        auto frame = Step(scene, input);
        const auto lift = [&] { return frame.instances[door.firstInstance].transform.position[1]; };
        Check(lift() == door.closedPosition[1], "Button worked outside the use distance");

        // Обходим напольную плиту справа, чтобы проверить только кнопку.
        input.deltaSeconds = 0.9f;
        input.camera.moveForward = 1;
        frame = Step(scene, input);
        Check(lift() == door.closedPosition[1], "Door opened without pressing Use");
        input.deltaSeconds = 0.4f;
        input.camera.moveForward = 0;
        input.camera.usePressed = true;
        input.camera.mode = CameraMode::Orbit;
        (void)Step(scene, input);
        input.camera.mode = CameraMode::Free;
        input.camera.usePressed = false;
        frame = Step(scene, input);
        Check(lift() == door.closedPosition[1], "Button worked in orbit mode");

        input.camera.usePressed = true;
        input.camera.mouseX = 400.0f;
        (void)Step(scene, input);
        input.camera.usePressed = false;
        input.camera.mouseX = -400.0f;
        frame = Step(scene, input);
        Check(lift() == door.closedPosition[1], "Button worked while looking away");

        input.camera.usePressed = true;
        input.camera.mouseX = 0.0f;
        input.deltaSeconds = static_cast<float>(SceneSimulation::TickSeconds);
        const auto advance = [&](int count)
        {
            for (int i = 0; i < count; ++i)
                scene.Tick(input);
            frame = scene.GetFrame({640, 480});
        };
        advance(1);
        const auto ray = scene.GetDebugUseRay();
        Check(ray && ray->result == DebugRayResult::Button &&
                  std::abs(ray->end[2] - level.buttons.front().bounds.maximum[2]) < 0.001f,
              "Use debug ray must stop at the hit button");
        input.camera.usePressed = false;
        advance(29);
        Check(lift() == door.closedPosition[1], "Gate moved before the relay delay elapsed");
        advance(2);
        Check(lift() > door.closedPosition[1], "Delayed Use did not start opening the gate");
        advance(150);
        Check(lift() == door.openPosition[1], "Gate did not fully open");
        std::vector<DebugBox> boxes;
        scene.CollectDebugBoxes(boxes);
        const auto moving =
            std::find_if(boxes.begin(),
                         boxes.end(),
                         [](const DebugBox& box) { return box.kind == DebugBoxKind::Door; });
        Check(moving != boxes.end() &&
                  std::abs(moving->minimum[1] - (door.collider->minimum[1] + lift())) < 0.001f,
              "Debug collider must follow the moving gate");

        input.camera.usePressed = true;
        advance(1);
        input.camera.usePressed = false;
        advance(29);
        Check(lift() == door.openPosition[1], "Gate closed before the relay delay elapsed");
        advance(2);
        Check(lift() < door.openPosition[1], "Second Use did not reverse the gate");
        advance(150);
        Check(lift() == door.closedPosition[1], "Gate did not fully close");
    }

    void TestSessionSave(const std::filesystem::path& path, const std::filesystem::path& directory)
    {
        const auto level = LoadLevel(path);
        const auto& door = level.doors.front();
        SystemRegistry original;
        auto& scene = static_cast<LevelScene&>(original.Register<IScene, LevelScene>(path));
        Check(original.Initialize(), "Door demo initialization failed for session save");
        scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
        scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
        scene.Tick({.deltaSeconds = 0.05f, .camera = {.usePressed = true}});
        const auto ray = scene.GetDebugUseRay();
        Check(ray && ray->result == DebugRayResult::Button,
              "Session setup did not press the real door button");
        scene.Tick({.deltaSeconds = 0.25f});
        const auto savedView = scene.GetFrame({640, 480}).camera.view;
        const auto save = directory / "slot-relay.json";
        Check(scene.SaveSession(save), "Could not save halfway through the relay delay");
        auto document = nlohmann::json::parse(ReadWholeFile(save));
        const auto& pending = document.at("pendingInputs");
        Check(pending.size() == 1 && pending[0]["target"] == "lift_gate" &&
                  pending[0]["input"] == "toggle" &&
                  std::abs(pending[0]["remainingSeconds"].get<double>() - 0.25) < 0.0001,
              "Save must contain one pending door toggle with a quarter-second left");

        SystemRegistry restored;
        auto& loaded = static_cast<LevelScene&>(
            restored.Register<IScene, LevelScene>(path.parent_path() / "movement_demo.json"));
        auto& renderer = restored.Register<IRenderer, NullRenderer>();
        Check(restored.Initialize(), "Could not start from another map before loading the session");
        const auto otherView = loaded.GetFrame({640, 480}).camera.view;
        document["pendingInputs"][0]["target"] = "missing_door";
        const auto broken = directory / "broken.json";
        std::ofstream(broken) << document.dump();
        bool rejected = false;
        try
        {
            loaded.LoadSession(broken, restored, renderer);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Check(rejected && loaded.GetFrame({640, 480}).camera.view == otherView,
              "A broken session must leave the running map untouched");

        loaded.LoadSession(save, restored, renderer);
        const auto frame = [&] { return loaded.GetFrame({640, 480}); };
        const auto height = [&]
        { return frame().instances[door.firstInstance].transform.position[1]; };
        Check(frame().camera.view == savedView && height() == door.closedPosition[1],
              "Loading from another map must restore the player's view and the closed gate");
        loaded.Tick({.deltaSeconds = 0.24f});
        Check(height() == door.closedPosition[1],
              "Restored toggle fired before the remaining time elapsed");
        loaded.Tick({.deltaSeconds = 0.02f});
        Check(height() > door.closedPosition[1], "Restored toggle did not open the door");
        loaded.Tick({.deltaSeconds = 0.8f});
        const auto midMotion = height();
        Check(midMotion > door.closedPosition[1] && midMotion < door.openPosition[1] &&
                  loaded.SaveSession(save),
              "Could not overwrite the slot with a moving door");
        loaded.Tick({.deltaSeconds = 3.0f});
        Check(height() == door.openPosition[1], "Door did not finish opening");
        loaded.Tick({.deltaSeconds = 3.0f});
        Check(height() == door.openPosition[1], "A duplicate toggle closed the restored door");

        const auto moved = nlohmann::json::parse(ReadWholeFile(save));
        Check(moved.at("pendingInputs").empty(), "An executed toggle was saved again");
        loaded.LoadSession(save, restored, renderer);
        std::vector<DebugBox> boxes;
        loaded.CollectDebugBoxes(boxes);
        const auto collider = std::ranges::find(boxes, DebugBoxKind::Door, &DebugBox::kind);
        Check(height() == midMotion && collider != boxes.end() &&
                  std::abs(collider->minimum[1] - (door.collider->minimum[1] + midMotion -
                                                   door.closedPosition[1])) < 0.001f,
              "The restored door mesh and its collider must be in the saved position");
        loaded.Tick({.deltaSeconds = 3.0f});
        Check(height() == door.openPosition[1], "The restored moving door lost its direction");

        Check(loaded.SendInput("lift_gate", "open") && loaded.SendInput("lift_gate", "close") &&
                  loaded.SaveSession(save),
              "Could not save two inputs due on the same tick");
        loaded.LoadSession(save, restored, renderer);
        loaded.Tick({.deltaSeconds = 3.0f});
        Check(height() == door.closedPosition[1],
              "Inputs with equal deadlines changed order after loading");
    }

    void TestGateWaitsForPlayer(const std::filesystem::path& path)
    {
        const auto level = LoadLevel(path);
        const auto& door = level.doors.front();
        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        Check(systems.Initialize(), "Door demo initialization failed");
        SceneTickInput input{.deltaSeconds = 0.05f};
        const auto advance = [&](int count)
        {
            for (int i = 0; i < count; ++i)
                scene.Tick(input);
            return scene.GetFrame({640, 480});
        };
        const auto height = [&](const SceneFrame& frame)
        { return frame.instances[door.firstInstance].transform.position[1]; };

        // Обходим плиту и возвращаемся к центру прохода между стойками.
        input.camera.moveRight = 1;
        advance(6);
        input.camera = {.moveForward = 1};
        advance(22);
        input.camera = {.moveRight = -1};
        advance(6);
        input.camera = {.moveForward = 1};
        const auto closed = advance(12);
        const auto stopped = EyePosition(closed.camera);
        Check(height(closed) == door.closedPosition[1] &&
                  std::abs(stopped[2] - (door.collider->maximum[2] + level.player->halfWidth)) <
                      0.003f,
              "Closed gate did not block walking");
        input.camera = {.usePressed = true};
        advance(1);
        const auto blocked = scene.GetDebugUseRay();
        Check(blocked && blocked->result == DebugRayResult::Blocked &&
                  std::abs(blocked->end[2] - door.collider->maximum[2]) < 0.001f,
              "Closed gate did not stop the Use ray at its surface");
        std::vector<DebugBox> boxes;
        scene.CollectDebugBoxes(boxes);
        const auto highlight = std::ranges::find(boxes, DebugBoxKind::TraceHit, &DebugBox::kind);
        Check(highlight != boxes.end() && highlight->minimum == door.collider->minimum &&
                  highlight->maximum == door.collider->maximum,
              "Debug highlight did not identify the collider hit by the Use ray");

        input.camera = {};
        Check(scene.SendInput("lift_gate", "open"), "Could not open the gate by name");
        Check(height(advance(54)) == door.openPosition[1], "Gate did not fully open");
        input.camera = {.usePressed = true};
        advance(1);
        const auto clear = scene.GetDebugUseRay();
        Check(clear && clear->result == DebugRayResult::Miss &&
                  clear->end[2] < door.collider->minimum[2],
              "Open gate still blocked the Use ray");

        input.camera = {.moveForward = 1};
        const auto occupied = advance(3);
        const auto z = EyePosition(occupied.camera)[2];
        Check(z > door.collider->minimum[2] && z < door.collider->maximum[2],
              "Player did not enter the doorway");

        input.camera.moveForward = 0;
        Check(scene.SendInput("lift_gate", "close"), "Could not close the gate by name");
        const auto resting = height(advance(60));
        Check(resting < door.openPosition[1] &&
                  resting - door.closedPosition[1] + door.collider->minimum[1] >=
                      level.player->height - 0.003f,
              "Gate did not stop above the player");
        Check(height(advance(10)) == resting, "Gate moved while the doorway was occupied");
        input.camera.moveForward = 1;
        advance(15);
        input.camera.moveForward = 0;
        Check(height(advance(60)) == door.closedPosition[1],
              "Gate did not resume closing after the player left");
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
                 "onEnter":[{"target":"right","input":"toggle"},{"target":"right","input":"open"}]},
                {"type":"relay","name":"timer","onTrigger":[
                 {"target":"right","input":"close","delaySeconds":0.75},
                 {"target":"right","input":"open","delaySeconds":0.25}]},
                {"type":"door","name":"left","openOffset":[0,1,0],"model":{"path":)"
                 << std::quoted(model) << R"(,"position":[-2,0,0]}},
                {"type":"door","name":"right","openOffset":[0,1,0],"model":{"path":)"
                 << std::quoted(model) << R"(,"position":[2,0,0]}}]})";
            Check(file.good(), "Could not write named target fixture");
        }
        const auto level = LoadLevel(path);
        Check(level.doors.size() == 2 && level.triggers.size() == 1,
              "Named target fixture must have two doors and one trigger");
        const auto left = level.doors.front().firstInstance;
        const auto right = level.doors.back().firstInstance;
        Check(level.instances[left].mesh == level.instances[right].mesh &&
                  level.instances[left].material == level.instances[right].material,
              "Door models must share imported resources");

        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        Check(systems.Initialize(), "Named target level initialization failed");
        const auto wide = scene.GetFrame({1280, 720});
        const auto narrow = scene.GetFrame({320, 640});
        Check(wide.camera.view == narrow.camera.view &&
                  wide.camera.projection != narrow.camera.projection &&
                  narrow.instances[right].transform.position[1] == 0.0f,
              "Reading a frame must only adapt the camera projection");
        SceneSimulation simulation(scene);
        for (int i = 0; i < 30; ++i)
            simulation.Advance(SceneSimulation::TickSeconds);
        const auto frame = scene.GetFrame({640, 480});
        Check(frame.instances[left].transform.position[1] == 0.0f &&
                  std::abs(frame.instances[right].transform.position[1] - 0.5f) < 1e-5f,
              "Same-time outputs must open only the named door in declaration order");

        Check(!scene.SendInput("missing", "open") && !scene.SendInput("left", "trigger") &&
                  !scene.SendInput("timer", "open"),
              "Runtime input must reject unknown targets and incompatible commands");
        const auto rightHeight = [&](float seconds)
        { return Step(scene, {.deltaSeconds = seconds}).instances[right].transform.position[1]; };
        Check(scene.SendInput("right", "toggle") && std::abs(rightHeight(0.25f) - 0.15625f) < 1e-5f,
              "Toggle must reverse a partially open door");
        Check(scene.SendInput("right", "open") && std::abs(rightHeight(0.25f) - 0.5f) < 1e-5f,
              "Open must reverse a closing door");
        Check(scene.SendInput("right", "close") && rightHeight(0.75f) == 0.0f,
              "Close must move the door back to its authored position");
        Check(scene.SendInput("timer", "trigger") && std::abs(rightHeight(1.0f) - 0.15625f) < 1e-5f,
              "Multiple delayed outputs in one tick must execute in timestamp order");
    }

    void TestButtonOcclusion(const std::filesystem::path& demo, const std::filesystem::path& path)
    {
        const auto utf8 =
            std::filesystem::absolute(demo.parent_path() / "door_panel.gltf").generic_u8string();
        const std::string model(utf8.begin(), utf8.end());
        for (const bool blocked : {false, true})
        {
            {
                std::ofstream file(path);
                file << R"({"version":1,"camera":{"position":[0,1,0]},"models":[],)";
                if (blocked)
                    file << R"("colliders":[{"position":[0,1,-0.5],"halfExtent":[1,1,0.05]}],)";
                file << R"("entities":[
                    {"type":"button","name":"far","position":[0,1,-1.8],"halfExtent":[0.2,0.2,0.1],
                     "onUse":{"target":"left","input":"open"}},
                    {"type":"button","name":"near","position":[0,1,-1],"halfExtent":[0.2,0.2,0.1],
                     "onUse":{"target":"right","input":"open"}},
                    {"type":"door","name":"left","openOffset":[0,1,0],"model":{"path":)"
                     << std::quoted(model) << R"(,"position":[-2,0,0]}},
                    {"type":"door","name":"right","openOffset":[0,1,0],"model":{"path":)"
                     << std::quoted(model) << R"(,"position":[2,0,0]}}]})";
                Check(file.good(), "Could not write button fixture");
            }
            const auto level = LoadLevel(path);
            SystemRegistry systems;
            auto& scene = systems.Register<IScene, LevelScene>(path);
            Check(systems.Initialize(), "Button fixture initialization failed");
            SceneTickInput input{.deltaSeconds = 0.5f};
            input.camera.usePressed = true;
            (void)Step(scene, input);
            const auto ray = scene.GetDebugUseRay();
            Check(ray &&
                      ray->result == (blocked ? DebugRayResult::Blocked : DebugRayResult::Button) &&
                      std::abs(ray->end[2] - (blocked ? -0.45f : -0.9f)) < 0.001f,
                  "Use debug ray must retain the actual intersection");
            input.camera.usePressed = false;
            const auto frame = Step(scene, input);
            Check(frame.instances[level.doors[0].firstInstance].transform.position[1] == 0.0f,
                  "Use selected a farther button");
            Check(frame.instances[level.doors[1].firstInstance].transform.position[1] ==
                      (blocked ? 0.0f : 0.5f),
                  "Use must select the closest button only when it is unobstructed");
        }
    }

    void TestReload(const std::filesystem::path& path)
    {
        std::ofstream(path) << R"({"version":1,"camera":{"position":[0,1,0]},"models":[]})";
        SystemRegistry systems;
        auto& scene = systems.Register<IScene, LevelScene>(path);
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Reload fixture initialization failed");
        (void)Step(scene,
                   {.deltaSeconds = 0.25f, .camera = {.moveForward = 1, .usePressed = true}});
        const auto before = scene.GetFrame({640, 480}).camera.view;
        std::ofstream(path) << R"({"version":)";
        bool rejected = false;
        try
        {
            scene.Reload(systems, renderer);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Check(rejected && scene.GetFrame({640, 480}).camera.view == before &&
                  scene.GetDebugUseRay().has_value(),
              "Invalid level reload must leave the current scene intact");

        std::ofstream(path) << R"({"version":1,"camera":{"position":[7,1,0]},"models":[]})";
        Check(scene.Reload(systems, renderer) && !scene.GetDebugUseRay(),
              "Reload must clear the recorded Use ray");
        const auto eye = EyePosition(scene.GetFrame({640, 480}).camera);
        Check(eye == std::array{7.0f, 1.0f, 0.0f}, "Reload must use the edited level");
    }

    class TrackingFileSystem final : public IFileSystem
    {
    public:
        bool Initialize(SystemRegistry&) override
        {
            return true;
        }

        void Shutdown() noexcept override
        {
        }

        void Mount(std::string_view, const std::filesystem::path&) override
        {
            throw std::logic_error("The fixture uses native paths");
        }

        std::unique_ptr<IReadFile> OpenRead(const std::filesystem::path& path) const override
        {
            ++reads_[path.filename()];
            return OpenReadFile(path);
        }

        void WriteAtomic(const std::filesystem::path& path,
                         std::span<const std::uint8_t> data) const override
        {
            WriteWholeFileAtomic(path, data);
        }

        std::size_t CountReads(const std::filesystem::path& name) const
        {
            const auto found = reads_.find(name);
            return found == reads_.end() ? 0 : found->second;
        }

    private:
        mutable std::unordered_map<std::filesystem::path, std::size_t> reads_;
    };

    void CopyFixtureFile(const std::filesystem::path& from, const std::filesystem::path& to)
    {
        std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing);
    }

    std::filesystem::path CopyDoorDemo(const std::filesystem::path& demo,
                                       const std::filesystem::path& dir)
    {
        const auto sourceLevels = demo.parent_path();
        const auto destLevels = dir / "Levels";
        const auto levelPath = destLevels / demo.filename();
        std::filesystem::create_directories(destLevels);
        for (const auto name : {"demo_beacon.glb",
                                "studio.hdr",
                                "checker.png",
                                "checker_normal.png",
                                "checker_ao.png"})
            CopyFixtureFile(sourceLevels.parent_path() / name, dir / name);
        for (const auto name :
             {"showcase_floor.gltf", "pressure_plate.gltf", "door_button.gltf", "door_panel.gltf"})
            CopyFixtureFile(sourceLevels / name, destLevels / name);
        CopyFixtureFile(demo, levelPath);
        return levelPath;
    }

    void TestDoorDemoResources(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto levelPath = CopyDoorDemo(demo, dir);
        const auto destLevels = levelPath.parent_path();
        const auto floor = destLevels / "showcase_floor.gltf";
        const auto texture = dir / "checker.png";
        CopyFixtureFile(floor, destLevels / "floor_shared.gltf");

        // Вторая модель пола ссылается на ту же внешнюю текстуру по тому же пути.
        std::ifstream source(demo);
        auto level = nlohmann::json::parse(source);
        level["models"].push_back({{"path", "floor_shared.gltf"}, {"position", {0, -3, 0}}});
        std::ofstream(levelPath) << level;

        SystemRegistry systems;
        auto& files =
            static_cast<TrackingFileSystem&>(systems.Register<IFileSystem, TrackingFileSystem>());
        auto& scene = systems.Register<IScene, LevelScene>(levelPath);
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Resource reload fixture initialization failed");

        const auto frame = scene.GetFrame({640, 480});
        std::vector<RenderInstance> left, right;
        for (const auto& instance : frame.instances)
        {
            const auto& position = instance.transform.position;
            if (position == std::array{-1.22f, 0.0f, -0.85f})
                left.push_back(instance);
            if (position == std::array{1.22f, 0.0f, -0.85f})
                right.push_back(instance);
        }
        Check(!left.empty() && left.size() == right.size(), "Expected two matching beacons");
        for (std::size_t i = 0; i < left.size(); ++i)
            Check(left[i].mesh == right[i].mesh && left[i].material == right[i].material &&
                      left[i].nodeMatrix == right[i].nodeMatrix,
                  "Beacon placements must share meshes and textured materials");
        Check(files.CountReads("demo_beacon.glb") == 1 && files.CountReads("checker.png") == 1,
              "Repeated models and external textures must be read once per load");
        const auto secondFloor =
            std::find_if(frame.instances.begin(),
                         frame.instances.end(),
                         [](const auto& instance)
                         { return instance.transform.position == std::array{0.0f, -3.0f, 0.0f}; });
        const auto& materials = scene.GetAssets().materials;
        Check(secondFloor != frame.instances.end() &&
                  materials.at(secondFloor->material).albedo.pixels ==
                      materials.at(frame.instances.front().material).albedo.pixels,
              "Baking the first material must leave the cached texture unchanged");

        const auto floorPixels = [&]() -> const auto&
        {
            const auto index = scene.GetFrame({640, 480}).instances.front().material;
            return scene.GetAssets().materials.at(index).albedo.pixels;
        };
        const auto floorHeight = [&]
        { return scene.GetFrame({640, 480}).instances.front().nodeMatrix.value()[13]; };
        const auto original = floorPixels();
        CopyFixtureFile(dir / "checker_normal.png", texture);
        Check(scene.Reload(systems, renderer) && floorPixels() != original &&
                  files.CountReads("checker.png") == 2,
              "Reload must read edits to an external texture referenced by unchanged models");

        nlohmann::json floorModel;
        {
            std::ifstream file(floor);
            floorModel = nlohmann::json::parse(file);
        }
        floorModel["nodes"][0]["translation"] = {0.0, 0.25, 0.0};
        std::ofstream(floor) << floorModel;
        Check(scene.Reload(systems, renderer) && floorHeight() == 0.25f &&
                  files.CountReads("demo_beacon.glb") == 3,
              "Reload must import the edited model using a fresh cache");

        const auto lastGoodPixels = floorPixels();
        std::ofstream(texture) << "Invalid image";
        bool rejected = false;
        try
        {
            scene.Reload(systems, renderer);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Check(rejected && floorPixels() == lastGoodPixels && floorHeight() == 0.25f,
              "An invalid texture must leave the running scene intact");
    }

    void TestIoEditing(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        const auto readDocument = [&]
        {
            std::ifstream file(path);
            return nlohmann::json::parse(file);
        };
        auto authored = readDocument();
        auto& outputs = authored["entities"][3]["onTrigger"];
        auto first = outputs;
        first["notes"] = "first output";
        const nlohmann::json second = {
            {"target", "lift_gate"}, {"input", "close"}, {"delaySeconds", 10.0}};
        outputs = nlohmann::json::array({first, second});
        std::ofstream(path) << authored;
        const auto door = LoadLevel(path).doors.front();

        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not start the I/O editing fixture");

        const auto snapshot = scene.InspectLevel();
        const auto connectionFrom = [&](std::string_view name)
        {
            const auto found = std::ranges::find_if(
                snapshot.connections,
                [&](const auto& link) { return snapshot.entities[link.source].name == name; });
            Check(found != snapshot.connections.end(), "Expected an output on the demo entity");
            return static_cast<std::size_t>(found - snapshot.connections.begin());
        };
        const auto relay = connectionFrom("gate_relay");
        const auto plate = connectionFrom("floor_plate");
        const auto rejects = [&](std::string_view target, std::string_view input, float delay)
        {
            try
            {
                scene.SetConnection(relay, target, input, delay);
                return false;
            }
            catch (const std::runtime_error&)
            {
                return true;
            }
        };
        Check(rejects("entrance", "open", 1.25f) && rejects("gate_relay", "open", 1.25f) &&
                  rejects("lift_gate", "open", -1.0f) && !scene.HasUnsavedChanges(),
              "Invalid I/O changes must leave the level untouched");

        scene.SetConnection(relay, "lift_gate", "open", 1.25f);
        scene.SetConnection(plate, "gate_relay", "trigger", 0.0f);
        Check(scene.HasUnsavedChanges() && readDocument() == authored,
              "Live I/O edits must stay off disk until Save level");
        const auto lift = [&]
        { return scene.GetFrame({640, 480}).instances[door.firstInstance].transform.position[1]; };
        const auto checkDelay = [&]
        {
            scene.Tick({.deltaSeconds = 1.24f});
            Check(lift() == door.closedPosition[1], "Gate moved before the edited relay delay");
            scene.Tick({.deltaSeconds = 0.02f});
            Check(lift() > door.closedPosition[1],
                  "Gate did not open after the edited relay delay");
        };
        Check(scene.SendInput("gate_relay", "trigger"), "Could not trigger the live relay");
        checkDelay();

        scene.SaveLevel();
        const auto saved = readDocument();
        const auto& entities = saved["entities"];
        const auto& savedOutputs = entities[3]["onTrigger"];
        Check(!scene.HasUnsavedChanges() && savedOutputs.is_array() && savedOutputs.size() == 2 &&
                  savedOutputs[0]["input"] == "open" && savedOutputs[0]["delaySeconds"] == 1.25 &&
                  savedOutputs[0]["notes"] == "first output" && savedOutputs[1] == second &&
                  entities[1]["onEnter"]["target"] == "gate_relay" &&
                  entities[1]["onEnter"]["input"] == "trigger" &&
                  entities[2]["onUse"] == authored["entities"][2]["onUse"],
              "Save must preserve output shape, unrelated links and custom fields");

        Check(scene.Reload(systems, renderer), "Edited I/O level did not reload");
        const auto reloaded = scene.InspectLevel();
        Check(reloaded.connections[relay].delaySeconds == 1.25f &&
                  reloaded.connections[relay].input == "open" &&
                  reloaded.entities[reloaded.connections[plate].target].name == "gate_relay" &&
                  reloaded.connections[plate].input == "trigger",
              "Reload did not restore the saved I/O edits");

        // Обходим напольную плиту и проверяем цепочку кнопка → реле → дверь.
        scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
        scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
        scene.Tick({.camera = {.usePressed = true}});
        const auto ray = scene.GetDebugUseRay();
        Check(ray && ray->result == DebugRayResult::Button, "Could not press the demo button");
        checkDelay();

        scene.SetConnection(relay, "lift_gate", "open", 1.5f);
        scene.SaveLevel();
        Check(readDocument()["entities"][3]["onTrigger"][0]["delaySeconds"] == 1.5,
              "A second save must use the most recent saved output as its baseline");
        scene.SetConnection(relay, "lift_gate", "open", 2.0f);
        auto external = readDocument();
        external["entities"][3]["onTrigger"][0]["delaySeconds"] = 3.0;
        std::ofstream(path) << external;
        bool conflict = false;
        try
        {
            scene.SaveLevel();
        }
        catch (const std::runtime_error&)
        {
            conflict = true;
        }
        Check(conflict && scene.HasUnsavedChanges() && readDocument() == external,
              "A conflicting edit on disk must keep the file and editor changes intact");
    }

    void TestIoStructureEditing(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        const auto readDocument = [&]
        {
            std::ifstream file(path);
            return nlohmann::json::parse(file);
        };
        auto authored = readDocument();
        authored["entities"][3]["onTrigger"]["notes"] = "original output";
        std::ofstream(path) << authored;
        const auto door = LoadLevel(path).doors.front();

        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not start the I/O structure editing fixture");

        const auto snapshot = scene.InspectLevel();
        const auto relay =
            std::ranges::find(snapshot.entities, "gate_relay", &InspectionEntity::name);
        Check(relay != snapshot.entities.end(), "Demo relay is missing");
        const auto source = static_cast<std::size_t>(relay - snapshot.entities.begin());
        const auto findOutput = [&](std::string_view input)
        {
            const auto current = scene.InspectLevel();
            const auto found = std::ranges::find_if(
                current.connections,
                [&](const auto& link) { return link.source == source && link.input == input; });
            Check(found != current.connections.end(), "Expected a matching relay output");
            return static_cast<std::size_t>(found - current.connections.begin());
        };
        scene.AddConnection(source, "lift_gate", "open", 1.25f);
        Check(scene.HasUnsavedChanges() && readDocument() == authored,
              "A new output must stay off disk until Save level");
        scene.SaveLevel();
        const auto multiple = readDocument()["entities"][3]["onTrigger"];
        Check(multiple.is_array() && multiple.size() == 2 &&
                  multiple[0] == authored["entities"][3]["onTrigger"] &&
                  multiple[1]["input"] == "open" && multiple[1]["delaySeconds"] == 1.25,
              "Adding an output must append it and preserve the existing object");

        scene.RemoveConnection(findOutput("toggle"));
        scene.SaveLevel();
        const auto remaining = readDocument()["entities"][3]["onTrigger"];
        Check(remaining.is_array() && remaining.size() == 1 && remaining[0] == multiple[1],
              "Removing an output must delete its row and preserve the other output");
        Check(scene.Reload(systems, renderer), "New output and deletion did not reload");

        const auto pressButton = [&]
        {
            // Идём к кнопке справа от напольной плиты.
            scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
            scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
            scene.Tick({.camera = {.usePressed = true}});
            const auto ray = scene.GetDebugUseRay();
            Check(ray && ray->result == DebugRayResult::Button, "Could not press the demo button");
        };
        const auto lift = [&]
        { return scene.GetFrame({640, 480}).instances[door.firstInstance].transform.position[1]; };
        pressButton();
        scene.Tick({.deltaSeconds = 1.24f});
        Check(lift() == door.closedPosition[1], "Deleted toggle fired at the original 0.5 s delay");
        scene.Tick({.deltaSeconds = 0.02f});
        Check(lift() > door.closedPosition[1], "New output did not fire after its 1.25 s delay");

        scene.RemoveConnection(findOutput("open"));
        scene.SaveLevel();
        Check(!readDocument()["entities"][3].contains("onTrigger") &&
                  scene.Reload(systems, renderer),
              "Removing the last output must produce a reloadable relay with no event field");
        pressButton();
        scene.Tick({.deltaSeconds = 3.0f});
        Check(lift() == door.closedPosition[1], "The relay with no outputs still opened the gate");

        scene.AddConnection(source, "lift_gate", "toggle", 0.75f);
        scene.SaveLevel();
        const auto restored = readDocument()["entities"][3]["onTrigger"];
        Check(restored.is_object() && restored["input"] == "toggle" &&
                  restored["delaySeconds"] == 0.75,
              "Adding the first output must recreate the event as an object");

        scene.RemoveConnection(findOutput("toggle"));
        auto external = readDocument();
        external["entities"][3]["onTrigger"]["delaySeconds"] = 3.0;
        std::ofstream(path) << external;
        bool conflict = false;
        try
        {
            scene.SaveLevel();
        }
        catch (const std::runtime_error&)
        {
            conflict = true;
        }
        Check(conflict && scene.HasUnsavedChanges() && readDocument() == external,
              "Deleting a changed row must preserve the file and pending editor changes");
    }

    void TestEntityEditing(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        const auto readDocument = [&]
        {
            std::ifstream file(path);
            return nlohmann::json::parse(file);
        };
        const auto findEntity = [](const auto& document, std::string_view name) -> const auto&
        {
            const auto& entries = document.at("entities");
            const auto found = std::ranges::find_if(
                entries, [&](const auto& entry) { return entry.at("name") == name; });
            Check(found != entries.end(), "Entity missing from the saved level");
            return *found;
        };
        const auto authored = readDocument();
        const auto door = LoadLevel(path).doors.front();

        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize() && scene.CanEditEntities(), "Could not start the entity editor");

        auto plate = scene.GetEditableTransform("floor_plate").value();
        plate.scale[0] = 0.9f;
        scene.SetEntityTransform("floor_plate", plate);
        scene.AddEntity({InspectionEntityKind::Relay, "editor_relay"});
        const auto draft = scene.InspectLevel();
        const auto entityIndex = [&](std::string_view name)
        {
            const auto entry = std::ranges::find(draft.entities, name, &InspectionEntity::name);
            Check(entry != draft.entities.end(), "New entity missing from inspector");
            return static_cast<std::size_t>(entry - draft.entities.begin());
        };
        const auto button = std::ranges::find(
            draft.connections, entityIndex("wall_button"), &InspectionConnection::source);
        Check(button != draft.connections.end(), "Demo button output is missing");
        scene.SetConnection(static_cast<std::size_t>(button - draft.connections.begin()),
                            "editor_relay",
                            "trigger",
                            0.0f);
        scene.AddConnection(entityIndex("editor_relay"), "lift_gate", "open", 1.25f);
        scene.AddConnection(entityIndex("gate_relay"), "editor_relay", "trigger", 4.0f);
        Check(scene.HasUnsavedChanges() && scene.NeedsEntityReload() &&
                  readDocument() == authored && !scene.SendInput("editor_relay", "trigger"),
              "A staged entity should appear in the editor before reaching disk or gameplay");
        scene.SaveLevel();

        const auto saved = readDocument();
        Check(!scene.HasUnsavedChanges() && scene.NeedsEntityReload() &&
                  findEntity(saved, "editor_relay")["onTrigger"]["target"] == "lift_gate" &&
                  findEntity(saved, "wall_button")["onUse"]["target"] == "editor_relay" &&
                  findEntity(saved, "floor_plate")["transform"]["scale"][0] == plate.scale[0],
              "One save must preserve entity, I/O, and earlier transform changes");
        Check(scene.Reload(systems, renderer) && !scene.NeedsEntityReload(),
              "The level with the new relay did not reload");

        const auto pressButton = [&]
        {
            // Обходим напольную плиту, чтобы дверь могла открыться только от кнопки.
            scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
            scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
            scene.Tick({.camera = {.usePressed = true}});
            const auto ray = scene.GetDebugUseRay();
            Check(ray && ray->result == DebugRayResult::Button, "Could not press the demo button");
        };
        const auto lift = [&]
        { return scene.GetFrame({640, 480}).instances[door.firstInstance].transform.position[1]; };
        pressButton();
        scene.Tick({.deltaSeconds = 1.24f});
        Check(lift() == door.closedPosition[1], "The new relay opened the door too early");
        scene.Tick({.deltaSeconds = 0.02f});
        Check(lift() > door.closedPosition[1], "The new relay did not open the door after reload");

        scene.RemoveEntity("editor_relay");
        const auto cleaned = scene.InspectLevel();
        Check(std::ranges::find(cleaned.entities, "editor_relay", &InspectionEntity::name) ==
                      cleaned.entities.end() &&
                  cleaned.connections.size() == 3,
              "Deleting the relay must clean the inspector's incoming and outgoing links");
        scene.SaveLevel();
        const auto removed = readDocument();
        const auto& relayOutputs = findEntity(removed, "gate_relay")["onTrigger"];
        Check(!findEntity(removed, "wall_button").contains("onUse") && relayOutputs.is_array() &&
                  relayOutputs.size() == 1 &&
                  relayOutputs.front() == findEntity(authored, "gate_relay")["onTrigger"],
              "Deleting a target must clean both JSON output shapes and preserve unrelated links");
        Check(scene.Reload(systems, renderer) && !scene.SendInput("editor_relay", "trigger"),
              "The removed relay is still an input target after reload");
        pressButton();
        scene.Tick({.deltaSeconds = 3.0f});
        Check(lift() == door.closedPosition[1], "The button still reached the removed relay");

        const auto camera = scene.GetFrame({640, 480}).camera.view;
        Check(scene.Reload(systems, renderer), "Could not reset the camera");
        const auto spawnView = scene.GetFrame({640, 480}).camera.view;
        Check(camera != spawnView, "Expected the button route to move the camera");
        scene.RemoveEntity("entrance");
        scene.SaveLevel();
        Check(!readDocument()["camera"].contains("spawn") && scene.Reload(systems, renderer),
              "Level with an inline camera did not reload");
        Check(std::ranges::equal(scene.GetFrame({640, 480}).camera.view,
                                 spawnView,
                                 [](float lhs, float rhs)
                                 { return std::abs(lhs - rhs) < 0.00001f; }),
              "Deleting the active spawn must preserve the effective camera pose");
    }

    void TestEntityRenaming(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        const auto readDocument = [&]
        {
            std::ifstream file(path);
            return nlohmann::json::parse(file);
        };
        auto authored = readDocument();
        auto& entities = authored["entities"];
        auto enter = entities[1]["onEnter"];
        entities[1]["onEnter"] = nlohmann::json::array({enter,
                                                        {{"target", "gate_relay"},
                                                         {"input", "trigger"},
                                                         {"delaySeconds", 2.0},
                                                         {"notes", {{"target", "gate_relay"}}}}});
        std::ofstream(path) << authored;
        const auto door = LoadLevel(path).doors.front();

        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not start the entity rename fixture");
        scene.RenameEntity("gate_relay", "gate_relay");
        const auto rejectName = [&](std::string_view name)
        {
            try
            {
                scene.RenameEntity("gate_relay", name);
            }
            catch (const std::runtime_error&)
            {
                return true;
            }
            return false;
        };
        Check(rejectName("lift_gate") && rejectName(" \t ") && !scene.HasUnsavedChanges() &&
                  !scene.NeedsEntityReload(),
              "A no-op or invalid rename must leave a clean level");

        scene.RenameEntity("gate_relay", "renamed_relay");
        scene.RenameEntity("entrance", "renamed_spawn");
        const auto draft = scene.InspectLevel();
        const auto relay =
            std::ranges::find(draft.entities, "renamed_relay", &InspectionEntity::name);
        Check(relay != draft.entities.end() && readDocument() == authored &&
                  scene.HasUnsavedChanges() && scene.NeedsEntityReload(),
              "The rename must appear in the draft before saving");
        const auto relayIndex = static_cast<std::size_t>(relay - draft.entities.begin());
        Check(
            std::ranges::count(draft.connections, relayIndex, &InspectionConnection::target) == 2 &&
                std::ranges::count(draft.connections, relayIndex, &InspectionConnection::source) ==
                    1,
            "The renamed relay must retain incoming and outgoing links in the inspector");
        scene.SaveLevel();

        auto expected = authored;
        expected["entities"][0]["name"] = "renamed_spawn";
        expected["camera"]["spawn"] = "renamed_spawn";
        expected["entities"][1]["onEnter"][1]["target"] = "renamed_relay";
        expected["entities"][2]["onUse"]["target"] = "renamed_relay";
        expected["entities"][3]["name"] = "renamed_relay";
        Check(readDocument() == expected && !scene.HasUnsavedChanges(),
              "Rename must update scalar and array links and the camera reference");
        Check(scene.Reload(systems, renderer) && !scene.NeedsEntityReload() &&
                  !scene.SendInput("gate_relay", "trigger"),
              "The renamed relay did not reload with its new name");

        // Обходим напольную плиту, чтобы проверить именно цепочку от настенной кнопки.
        scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
        scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
        scene.Tick({.camera = {.usePressed = true}});
        const auto ray = scene.GetDebugUseRay();
        Check(ray && ray->result == DebugRayResult::Button, "Could not press the demo button");
        const auto lift = [&]
        { return scene.GetFrame({640, 480}).instances[door.firstInstance].transform.position[1]; };
        scene.Tick({.deltaSeconds = 0.49f});
        Check(lift() == door.closedPosition[1], "The rename changed the relay delay");
        scene.Tick({.deltaSeconds = 0.02f});
        Check(lift() > door.closedPosition[1], "The renamed relay did not open the door");
    }

    void TestEntityDuplication(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        const auto readDocument = [&]
        {
            std::ifstream file(path);
            return nlohmann::json::parse(file);
        };
        auto authored = readDocument();
        authored["entities"][3]["onTrigger"]["notes"] = "copied output";
        std::ofstream(path) << authored;
        const auto door = LoadLevel(path).doors.front();

        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not start the entity duplication fixture");

        const auto indexOf = [](const LevelInspection& level, std::string_view name)
        {
            const auto found = std::ranges::find(level.entities, name, &InspectionEntity::name);
            Check(found != level.entities.end(), "Expected entity in the inspector");
            return static_cast<std::size_t>(found - level.entities.begin());
        };
        auto plate = scene.GetEditableTransform("floor_plate").value();
        plate.position[0] += 0.05f;
        plate.scale = {0.9f, 1.1f, 1.05f};
        plate.yaw = 0.12f;
        plate.pitch = 0.1f;
        scene.SetEntityTransform("floor_plate", plate);
        scene.AddConnection(
            indexOf(scene.InspectLevel(), "gate_relay"), "lift_gate", "close", 6.0f);
        const auto relayCopy = scene.DuplicateEntity("gate_relay");
        const auto secondRelay = scene.DuplicateEntity("gate_relay");
        const auto plateCopy = scene.DuplicateEntity("floor_plate");
        Check(relayCopy == "gate_relay_copy" && secondRelay == "gate_relay_copy_2" &&
                  scene.HasUnsavedChanges() && scene.NeedsEntityReload() &&
                  readDocument() == authored,
              "Duplicates must have unique names and stay in the draft until saved");
        const auto draft = scene.InspectLevel();
        const auto copiedRelayIndex = indexOf(draft, relayCopy);
        const auto sourceRelayIndex = indexOf(draft, "gate_relay");
        Check(std::ranges::count(
                  draft.connections, copiedRelayIndex, &InspectionConnection::source) == 2 &&
                  std::ranges::count(
                      draft.connections, copiedRelayIndex, &InspectionConnection::target) == 0 &&
                  std::ranges::count(
                      draft.connections, sourceRelayIndex, &InspectionConnection::target) == 1,
              "The relay copy must retain its outputs without copying incoming links");
        const auto checkTransform = [&]
        {
            const auto copy = scene.GetEditableTransform(plateCopy).value();
            Check(copy.position == plate.position && copy.scale == plate.scale &&
                      std::abs(copy.yaw - plate.yaw) < 0.00001f &&
                      std::abs(copy.pitch - plate.pitch) < 0.00001f,
                  "Duplication must copy the current position, rotation and scale");
        };
        checkTransform();

        const auto button = std::ranges::find(
            draft.connections, indexOf(draft, "wall_button"), &InspectionConnection::source);
        Check(button != draft.connections.end(), "Expected the button output");
        scene.SetConnection(static_cast<std::size_t>(button - draft.connections.begin()),
                            relayCopy,
                            "trigger",
                            0.0f);
        scene.SaveLevel();
        const auto saved = readDocument();
        const auto& entities = saved["entities"];
        auto expectedRelay = entities[sourceRelayIndex];
        expectedRelay["name"] = relayCopy;
        auto expectedPlate = entities[indexOf(draft, "floor_plate")];
        expectedPlate["name"] = plateCopy;
        Check(entities[copiedRelayIndex] == expectedRelay &&
                  entities[indexOf(draft, plateCopy)] == expectedPlate &&
                  expectedRelay["onTrigger"][0]["notes"] == "copied output" &&
                  expectedRelay["onTrigger"][1]["input"] == "close",
              "JSON must retain the copied transforms, outputs and custom fields");
        Check(scene.Reload(systems, renderer) && !scene.NeedsEntityReload(),
              "The duplicated level did not reload");
        checkTransform();

        // Обходим обе напольные плиты и запускаем копию реле настенной кнопкой.
        scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
        scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
        scene.Tick({.camera = {.usePressed = true}});
        const auto ray = scene.GetDebugUseRay();
        Check(ray && ray->result == DebugRayResult::Button, "Could not press the demo button");
        const auto lift = [&]
        { return scene.GetFrame({640, 480}).instances[door.firstInstance].transform.position[1]; };
        scene.Tick({.deltaSeconds = 0.49f});
        Check(lift() == door.closedPosition[1], "The copied relay opened the door too early");
        scene.Tick({.deltaSeconds = 0.02f});
        Check(lift() > door.closedPosition[1], "The copied relay failed to open the door");
    }

    void TestEditHistory(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        const auto readDocument = [&]
        {
            std::ifstream file(path);
            return nlohmann::json::parse(file);
        };
        const auto authored = readDocument();
        const auto door = LoadLevel(path).doors.front();
        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize() && !scene.CanUndo() && !scene.CanRedo(),
              "A newly opened level must have empty edit history");

        const auto originalPosition = scene.GetEditableTransform("floor_plate")->position;
        auto plate = scene.GetEditableTransform("floor_plate").value();
        scene.SetEditGestureActive(true);
        plate.position[0] += 0.01f;
        scene.SetEntityTransform("floor_plate", plate);
        plate.position[0] += 0.02f;
        scene.SetEntityTransform("floor_plate", plate);
        scene.SetEditGestureActive(false);
        scene.Undo();
        Check(!scene.CanUndo() && scene.CanRedo() && !scene.HasUnsavedChanges() &&
                  scene.GetEditableTransform("floor_plate")->position == originalPosition,
              "One undo must restore the position before the whole drag");
        scene.Redo();
        Check(scene.GetEditableTransform("floor_plate")->position == plate.position,
              "Redo must restore the final position of the drag");
        scene.Undo();

        const auto copyName = scene.DuplicateEntity("gate_relay");
        Check(!scene.CanRedo(), "A different edit must discard the abandoned redo branch");
        const auto buttonOutput = [](const LevelInspection& level)
        {
            const auto found =
                std::ranges::find_if(level.connections,
                                     [&](const auto& link)
                                     { return level.entities[link.source].name == "wall_button"; });
            Check(found != level.connections.end(), "Expected the wall button output");
            return static_cast<std::size_t>(found - level.connections.begin());
        };
        const auto checkLinks = [&](bool hasCopy, std::string_view target)
        {
            const auto level = scene.InspectLevel();
            const auto copy = std::ranges::find(level.entities, copyName, &InspectionEntity::name);
            const auto& output = level.connections[buttonOutput(level)];
            Check((copy != level.entities.end()) == hasCopy &&
                      level.entities[output.target].name == target && output.input == "trigger",
                  "The undo or redo step did not restore the expected entities and I/O");
            if (hasCopy)
            {
                const auto index = static_cast<std::size_t>(copy - level.entities.begin());
                Check(std::ranges::any_of(level.connections,
                                          [&](const auto& link)
                                          {
                                              return link.source == index &&
                                                     level.entities[link.target].name ==
                                                         "lift_gate" &&
                                                     link.input == "toggle" &&
                                                     link.delaySeconds == 0.5f;
                                          }),
                      "The restored relay copy must keep its output");
            }
        };
        scene.SetConnection(buttonOutput(scene.InspectLevel()), copyName, "trigger", 0.0f);
        checkLinks(true, copyName);
        scene.Undo();
        checkLinks(true, "gate_relay");
        scene.Undo();
        checkLinks(false, "gate_relay");
        Check(!scene.CanUndo() && scene.CanRedo() && !scene.HasUnsavedChanges() &&
                  !scene.NeedsEntityReload() && readDocument() == authored,
              "Undoing both steps must leave the level and disk unchanged");
        scene.Redo();
        checkLinks(true, "gate_relay");
        scene.Redo();
        checkLinks(true, copyName);
        Check(scene.CanUndo() && !scene.CanRedo() && scene.HasUnsavedChanges(),
              "Redoing both steps must restore unsaved changes");

        scene.SaveLevel();
        auto expected = authored;
        expected["entities"][2]["onUse"]["target"] = copyName;
        expected["entities"][2]["onUse"]["delaySeconds"] = 0.0;
        auto relay = expected["entities"][3];
        relay["name"] = copyName;
        expected["entities"].push_back(relay);
        Check(readDocument() == expected && !scene.HasUnsavedChanges(),
              "Save must write the reapplied copy and button link");
        scene.Undo();
        checkLinks(true, "gate_relay");
        Check(scene.HasUnsavedChanges() && readDocument() == expected,
              "Undo after save must change the draft and keep the written level");
        scene.Redo();
        checkLinks(true, copyName);
        Check(!scene.HasUnsavedChanges(), "Redo to the saved state must clear the dirty flag");
        Check(scene.Reload(systems, renderer) && !scene.CanUndo() && !scene.CanRedo(),
              "Reload must open a fresh history");
        checkLinks(true, copyName);

        // Проверяем, что сохранённая кнопка передаёт команду восстановленной копии реле.
        scene.Tick({.deltaSeconds = 0.4f, .camera = {.moveRight = 1}});
        scene.Tick({.deltaSeconds = 0.9f, .camera = {.moveForward = 1}});
        scene.Tick({.camera = {.usePressed = true}});
        const auto ray = scene.GetDebugUseRay();
        Check(ray && ray->result == DebugRayResult::Button, "Could not press the demo button");
        const auto lift = [&]
        { return scene.GetFrame({640, 480}).instances[door.firstInstance].transform.position[1]; };
        scene.Tick({.deltaSeconds = 0.49f});
        Check(lift() == door.closedPosition[1], "The restored relay opened the door too early");
        scene.Tick({.deltaSeconds = 0.02f});
        Check(lift() > door.closedPosition[1], "The restored relay failed to open the door");
    }

    void TestViewportPicking(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Viewport fixture initialization failed");
        const auto pick = [&](RHI::Extent2D extent, const std::array<float, 3>& point)
        {
            const auto camera = scene.GetFrame(extent).camera;
            const auto matrix = MultiplyTransformMatrices(camera.projection, camera.view);
            std::array<float, 4> clip{};
            for (std::size_t row = 0; row < clip.size(); ++row)
                clip[row] = matrix[12 + row] + matrix[row] * point[0] + matrix[4 + row] * point[1] +
                            matrix[8 + row] * point[2];
            return scene.PickEntity(camera, {clip[0] / clip[3], clip[1] / clip[3]});
        };
        constexpr std::array button{1.22f, 1.30f, -0.45f};
        Check(pick({1280, 720}, button) == "wall_button" &&
                  pick({640, 480}, button) == "wall_button",
              "The wall button must be pickable at both viewport aspect ratios");
        Check(pick({1280, 720}, {0.15f, 1.10f, -0.85f}) == "lift_gate",
              "The door geometry did not receive its click");
        Check(pick({1280, 720}, {0.0f, 0.14f, 1.85f}) == "floor_plate",
              "The plate geometry did not receive its click");
        Check(!scene.PickEntity(scene.GetFrame({1280, 720}).camera, {1.01f, 0.0f}) &&
                  !scene.GetSelectionBounds("gate_relay"),
              "An out-of-viewport click or relay must have no spatial selection");

        const auto closed = scene.GetSelectionBounds("lift_gate");
        Check(closed && closed->kind == DebugBoxKind::Selection &&
                  scene.SendInput("lift_gate", "open"),
              "The door must have selection bounds and accept its open command");
        scene.Tick({.deltaSeconds = 3.0f});
        const auto opened = scene.GetSelectionBounds("lift_gate");
        Check(opened && std::abs(opened->minimum[1] - closed->minimum[1] - 2.6f) < 0.0001f &&
                  std::abs(opened->maximum[1] - closed->maximum[1] - 2.6f) < 0.0001f,
              "The selection box must follow the moving door");

        nlohmann::json document;
        {
            std::ifstream file(path);
            document = nlohmann::json::parse(file);
        }
        // Модель без имени перекрывает кнопку между ней и точкой появления.
        document["models"].push_back({{"path", "door_panel.gltf"}, {"position", {1.22, 0, 0.4}}});
        std::ofstream(path) << document;
        Check(scene.Reload(systems, renderer) && !pick({1280, 720}, button),
              "The click must stop at unowned geometry in front of the button");
    }

    void TestRegisteredEntity(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        // Второе описание проверяет, что загрузчик и I/O используют реестр классов.
        static constexpr std::array keys{EntityKey{"destination", true}};
        static constexpr std::array inputs{
            EntityInputDefinition{"Travel",
                                  +[](std::span<const std::string> values) -> EntityInputResult
                                  { return {.fireOutput = true, .nextLevel = values.front()}; }}};
        static constexpr EntityClass portal{
            "test_portal", "Test portal", keys, inputs, "Travel", "OnTravel"};
        EntityClassRegistry registry;
        registry.Register(portal);
        const auto path = CopyDoorDemo(demo, dir);
        std::ofstream(path.parent_path() / "test_exit.json")
            << R"({"version":1,"camera":{"position":[2,1,3]},"models":[],"entities":[)"
               R"({"type":"spawn","name":"destination","position":[2,1,3]}]})";
        const auto model = LoadLevel(path).doors.front().firstInstance;
        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(
            path, std::filesystem::path{}, nullptr, &registry));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not initialize registered entity fixture");

        scene.AddRegisteredEntity("test_portal",
                                  {InspectionEntityKind::Trigger, "portal", {-3, 0, 0}},
                                  std::array<std::string, 1>{"missing.json"});
        Check(scene.GetEntityClass("portal") == &portal &&
                  scene.GetEntityProperties("portal") == std::vector<std::string>{"missing.json"},
              "Inspector must expose the same registered descriptor and its properties");
        const auto draft = scene.InspectLevel();
        const auto index = [&](std::string_view name)
        {
            const auto match = std::ranges::find(draft.entities, name, &InspectionEntity::name);
            Check(match != draft.entities.end(), "Registered entity target is missing");
            return static_cast<std::size_t>(match - draft.entities.begin());
        };
        scene.AddConnection(index("portal"), "lift_gate", "open", 0);
        scene.AddConnection(index("gate_relay"), "portal", "Travel", 0.25f);
        scene.RenameEntity("portal", "renamed_portal");
        scene.SaveLevel();
        Check(scene.Reload(systems, renderer) && !scene.SendInput("renamed_portal", "trigger") &&
                  scene.SendInput("renamed_portal", "Travel"),
              "The class must keep its named input and reject undeclared commands");
        const auto reloaded = scene.InspectLevel();
        Check(std::ranges::any_of(reloaded.connections,
                                  [&](const auto& link)
                                  {
                                      return link.output == "OnTravel" &&
                                             reloaded.entities[link.source].name ==
                                                 "renamed_portal";
                                  }),
              "The declared output must survive rename, save and reload");
        const auto lift = [&]
        { return scene.GetFrame({640, 480}).instances[model].transform.position[1]; };
        const auto closed = lift();
        scene.Tick({.deltaSeconds = 0.1f});
        Check(lift() > closed, "Registered handler did not fire its declared output");
        bool rejected = false;
        try
        {
            scene.ApplyPendingLevelChange(systems, renderer);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Check(rejected && scene.GetEntityClass("renamed_portal") == &portal &&
                  !scene.ApplyPendingLevelChange(systems, renderer),
              "A failed transition must preserve the active scene and consume the request");

        scene.SetEntityProperties("renamed_portal", std::array<std::string, 1>{"test_exit.json"});
        scene.SaveLevel();
        Check(scene.Reload(systems, renderer) && scene.SendInput("gate_relay", "trigger"),
              "Updated registered properties must save and reload");
        scene.Tick({.deltaSeconds = 0.2f});
        Check(!scene.ApplyPendingLevelChange(systems, renderer),
              "Registered inputs must honor the link delay");
        scene.Tick({.deltaSeconds = 0.1f});
        Check(scene.ApplyPendingLevelChange(systems, renderer) &&
                  scene.InspectLevel().entities.front().name == "destination" &&
                  EyePosition(scene.GetFrame({640, 480}).camera) == std::array{2.0f, 1.0f, 3.0f},
              "The queued input must load the destination at its spawn");
    }

    class TestAudio final : public IAudioSystem
    {
    public:
        bool Initialize(SystemRegistry&) override
        {
            return true;
        }
        void Shutdown() noexcept override
        {
            mixer.ReplaceEmitters({}, {});
        }
        std::shared_ptr<const AudioClip> LoadClip(const std::filesystem::path& path) const override
        {
            Check(path.filename() == "test.wav" || path.filename() == "door_motor.wav" ||
                      path.filename() == "button_click.wav",
                  "Expected the registered WAV path");
            return std::make_shared<const AudioClip>(AudioClip{{0.5f}});
        }
        void ReplaceEmitters(std::vector<AudioEmitter> emitters,
                             AudioListener listener) noexcept override
        {
            mixer.ReplaceEmitters(std::move(emitters), listener);
            commandCounts.fill(0);
        }
        void SetListener(AudioListener listener) noexcept override
        {
            mixer.SetListener(listener);
        }
        void SetEmitterPosition(std::size_t emitter, AudioPosition position) noexcept override
        {
            mixer.SetEmitterPosition(emitter, position);
        }
        void Command(std::size_t emitter, AudioCommand command) noexcept override
        {
            if (emitter < commandCounts.size())
                ++commandCounts[emitter];
            mixer.Command(emitter, command);
        }
        bool IsPlaying(std::size_t emitter) const noexcept override
        {
            return mixer.IsPlaying(emitter);
        }

        SpatialMixer mixer;
        std::array<std::size_t, 2> commandCounts{};
    };

    void TestAnimationDemo(const std::filesystem::path& path, const std::filesystem::path& save)
    {
        EntityClassRegistry classes;
        RegisterGameEntityClasses(classes);
        SystemRegistry systems;
        auto& audio = static_cast<TestAudio&>(systems.Register<IAudioSystem, TestAudio>());
        auto& scene = static_cast<LevelScene&>(
            systems.Register<IScene, LevelScene>(path, std::filesystem::path{}, nullptr, &classes));
        systems.DependsOn<IScene, IAudioSystem>();
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not initialize the animation demo");
        const auto arm = [&]
        {
            const auto frame = scene.GetFrame({640, 480});
            const auto instance = std::ranges::find_if(
                frame.instances, [](const auto& item) { return !item.deformedVertices.empty(); });
            Check(instance != frame.instances.end(), "Demo does not contain a skinned mesh");
            return instance->deformedVertices[instance->deformedVertices.size() / 2];
        };
        const auto initial = arm();
        const auto press = [&] { scene.Tick({.camera = {.usePressed = true}}); };
        const auto advance = [&](float seconds) { scene.Tick({.deltaSeconds = seconds}); };
        press();
        Check(scene.GetDebugUseRay() && scene.GetDebugUseRay()->result == DebugRayResult::Button,
              "The animation demo button is outside the use ray");
        advance(0.3f);
        const auto opening = arm();
        Check(opening.position != initial.position && opening.normal != initial.normal &&
                  !audio.IsPlaying(0) && audio.commandCounts[0] == 0,
              "Skin did not deform before the event or the click was premature");
        advance(0.11f);
        Check(audio.commandCounts[0] == 0, "Opening sounded before 0.42 seconds");
        advance(0.02f);
        Check(audio.IsPlaying(0) && audio.commandCounts[0] == 1,
              "Opening did not play the click at its marker");
        advance(1.0f);
        const auto opened = arm();
        Check(opened.position != initial.position && audio.commandCounts[0] == 1,
              "Opening did not reach its end pose or replayed the marker");

        press();
        advance(0.3f);
        const auto closing = arm();
        Check(closing.position != opened.position && closing.position != initial.position &&
                  scene.SaveSession(save),
              "Second press did not start the closing animation");
        advance(0.29f);
        Check(audio.commandCounts[0] == 1, "Closing sounded before 0.60 seconds");
        advance(0.02f);
        Check(audio.commandCounts[0] == 2, "Closing did not play the click at its marker");
        advance(1.0f);
        Check(arm().position == initial.position && audio.commandCounts[0] == 2,
              "Closing did not return to its rest pose or replayed the marker");

        scene.LoadSession(save, systems, renderer);
        Check(arm().position == closing.position && audio.commandCounts[0] == 0,
              "The clip pose or marker was not restored from the save");
        advance(0.31f);
        Check(audio.commandCounts[0] == 1, "The restored marker did not fire exactly once");

        Check(!scene.SendInput("mechanism", "SetAnimation", "Unknown") &&
                  !scene.SendInput("mechanism", "SetAnimation") &&
                  scene.SendInput("mechanism", "SetAnimation", "Unlatch"),
              "SetAnimation did not validate and accept a clip name");
        advance(0.2f);
        const auto stopped = arm();
        Check(scene.SendInput("mechanism", "StopAnimation"), "Cannot stop the clip through I/O");
        advance(1.5f);
        Check(arm().position == stopped.position && audio.commandCounts[0] == 1,
              "StopAnimation did not freeze the pose and cancel its pending marker");

        const auto inspection = scene.InspectLevel();
        const auto edge = std::ranges::find(
            inspection.connections, "ToggleAnimation", &InspectionConnection::input);
        Check(edge != inspection.connections.end(), "Cannot find the toggle connection");
        const auto index = static_cast<std::size_t>(edge - inspection.connections.begin());
        scene.SetParameterizedConnection(index, "mechanism", "SetAnimation", 0.2f, "Unlatch");
        press();
        scene.SetParameterizedConnection(index, "mechanism", "SetAnimation", 0.2f, "Latch");
        Check(scene.GetConnectionParameters().at(index) == "Latch" && scene.SaveSession(save),
              "Could not save the delayed parameterized input");
        scene.LoadSession(save, systems, renderer);
        advance(0.19f);
        Check(arm().position == stopped.position, "The restored parameterized input ran too early");
        advance(0.9f);
        Check(arm().position == opened.position && audio.commandCounts[0] == 1,
              "The saved command did not retain its original clip name");

        const auto distance = [](const auto& a, const auto& b)
        { return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]); };
        const auto samePose = [&](const auto& a, const auto& b)
        {
            return distance(a.position, b.position) < 1e-5f && distance(a.normal, b.normal) < 1e-5f;
        };
        Check(scene.Reload(systems, renderer), "Could not reset the animation demo");
        press();
        advance(0.16f);
        const auto beforeReverse = arm();
        press();
        Check(samePose(arm(), beforeReverse), "Reversing the latch jumped to another pose");
        advance(0.04f);
        const auto duringBlend = arm();
        Check(distance(duringBlend.position, initial.position) <
                      distance(beforeReverse.position, initial.position) &&
                  audio.commandCounts[0] == 0 && scene.SaveSession(save),
              "The latch did not move towards closed silently or could not save its transition");
        advance(0.03f);
        const auto expectedPose = arm();
        scene.LoadSession(save, systems, renderer);
        Check(samePose(arm(), duringBlend) && audio.commandCounts[0] == 0,
              "Loading mid-transition changed the pose or played an early click");
        advance(0.03f);
        Check(samePose(arm(), expectedPose), "Loading mid-transition changed subsequent motion");
        advance(0.15f);
        Check(audio.commandCounts[0] == 0, "The resumed closing clip clicked before contact");
        advance(0.02f);
        Check(audio.commandCounts[0] == 1, "The resumed closing clip missed its marker");
        advance(0.75f);
        Check(samePose(arm(), initial) && audio.commandCounts[0] == 1,
              "The interrupted opening clip emitted a click or the latch stayed open");

        Check(scene.Reload(systems, renderer), "Could not reset the animation demo");
        press();
        advance(0.18f);
        press();
        advance(0.04f);
        const auto beforeSecondReverse = arm();
        press();
        Check(samePose(arm(), beforeSecondReverse),
              "Interrupting an active blend changed the pose");
        advance(0.20f);
        Check(audio.commandCounts[0] == 0, "A canceled clip played its marker after rapid toggles");
        advance(0.10f);
        Check(audio.commandCounts[0] == 1, "The active clip missed its marker after rapid toggles");
        advance(0.60f);
        Check(samePose(arm(), opened) && audio.commandCounts[0] == 1,
              "Rapid toggles did not return to the open pose with a single click");

        Check(scene.Reload(systems, renderer), "Could not reset the animation demo");
        press();
        advance(0.16f);
        press();
        advance(0.04f);
        const auto beforeStop = arm();
        Check(scene.SendInput("mechanism", "StopAnimation"), "Cannot stop an active transition");
        advance(0.5f);
        Check(samePose(arm(), beforeStop) && audio.commandCounts[0] == 0 && scene.SaveSession(save),
              "Stopping a transition did not freeze its pose silently");
        scene.LoadSession(save, systems, renderer);
        advance(0.5f);
        Check(samePose(arm(), beforeStop) && audio.commandCounts[0] == 0,
              "Loading a stopped transition changed its pose or restored a canceled marker");
    }

    void TestDoorEvents(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        const auto level = LoadLevel(path);
        const auto& door = level.doors.front();
        EntityClassRegistry registry;
        RegisterGameEntityClasses(registry);
        SystemRegistry systems;
        auto& audio = static_cast<TestAudio&>(systems.Register<IAudioSystem, TestAudio>());
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(
            path, std::filesystem::path{}, nullptr, &registry));
        systems.DependsOn<IScene, IAudioSystem>();
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not initialize the door audio fixture");

        scene.AddRegisteredEntity("ambient_generic",
                                  {InspectionEntityKind::Point, "speaker", {1, 1, 2}},
                                  std::array<std::string, 5>{"test.wav", "6", "0", "true", "true"});
        scene.AddOutputConnection(
            level.triggers.front().entityIndex, EndTouchOutput, "speaker", "ToggleSound", 0.0f);
        scene.AddOutputConnection(
            door.entityIndex, FullyOpenOutput, "speaker", "ToggleSound", 0.0f);
        scene.AddOutputConnection(
            door.entityIndex, BlockedClosingOutput, "speaker", "ToggleSound", 0.0f);
        scene.AddOutputConnection(
            door.entityIndex, FullyClosedOutput, "speaker", "ToggleSound", 0.0f);
        const auto countDoorOutputs = [&]
        {
            return std::ranges::count(
                scene.InspectLevel().connections, door.entityIndex, &InspectionConnection::source);
        };
        Check(countDoorOutputs() == 3, "Door outputs are missing from the inspector");
        scene.Undo();
        Check(countDoorOutputs() == 2, "Undo removed the wrong door output");
        scene.Redo();
        Check(countDoorOutputs() == 3, "Redo did not restore the door output");
        scene.SaveLevel();
        Check(scene.Reload(systems, renderer) && countDoorOutputs() == 3,
              "Door events were not restored from the saved level");

        constexpr std::size_t motor = 0;
        constexpr std::size_t speaker = 1;
        const auto advance = [&](int count, int forward = 0)
        {
            SceneTickInput input{.deltaSeconds = 0.05f, .camera = {.moveForward = forward}};
            for (int i = 0; i < count; ++i)
                scene.Tick(input);
            const auto frame = scene.GetFrame({640, 480});
            return frame.instances[door.firstInstance].transform.position[1];
        };
        Check(!audio.IsPlaying(motor) && audio.commandCounts[speaker] == 0,
              "Door emitted an arrival event or playing sound at spawn");
        Check(advance(16, 1) > door.closedPosition[1] && audio.IsPlaying(motor),
              "Motor did not start when the player entered the plate");
        Check(advance(52) == door.openPosition[1] && !audio.IsPlaying(motor) &&
                  audio.IsPlaying(speaker) && audio.commandCounts[speaker] == 1,
              "Fully open must stop the motor and fire its output once");

        const float closing = advance(17, 1);
        Check(closing < door.openPosition[1] && closing > door.closedPosition[1] &&
                  audio.IsPlaying(motor) && !audio.IsPlaying(speaker) &&
                  audio.commandCounts[speaker] == 2,
              "OnEndTouch did not start closing and fire once after leaving the plate");
        const float blocked = advance(30);
        std::array<float, 2> pcm;
        audio.mixer.Mix(pcm);
        Check(blocked < closing && blocked > door.closedPosition[1] && !audio.IsPlaying(motor) &&
                  audio.IsPlaying(speaker) && audio.commandCounts[speaker] == 3 &&
                  pcm == std::array<float, 2>{},
              "Blocked closing must fire once and stop the audible motor");
        Check(advance(10) == blocked && audio.commandCounts[speaker] == 3 &&
                  !audio.IsPlaying(motor),
              "The blocked door repeated its output or resumed its motor too early");
        Check(advance(7, 1) < blocked && audio.IsPlaying(motor),
              "Motor did not resume when the player cleared the doorway");
        Check(advance(50) == door.closedPosition[1] && !audio.IsPlaying(motor) &&
                  !audio.IsPlaying(speaker) && audio.commandCounts[speaker] == 4,
              "Fully closed must stop the motor and fire its output once");
    }

    void TestAmbientEntity(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        EntityClassRegistry registry;
        RegisterGameEntityClasses(registry);
        const auto path = CopyDoorDemo(demo, dir);
        SystemRegistry systems;
        auto& audio = systems.Register<IAudioSystem, TestAudio>();
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(
            path, std::filesystem::path{}, nullptr, &registry));
        systems.DependsOn<IScene, IAudioSystem>();
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not initialize ambient entity fixture");

        scene.AddRegisteredEntity(
            "ambient_generic",
            {InspectionEntityKind::Point, "speaker", {1, 1, 2}},
            std::array<std::string, 5>{"test.wav", "6", "0.7", "true", "true"});
        auto transform = scene.GetEditableTransform("speaker").value();
        transform.position[0] = 2;
        scene.SetEntityTransform("speaker", transform);
        scene.SaveLevel();
        const auto saved = [&]
        {
            std::ifstream input(path);
            return nlohmann::json::parse(input);
        }();
        const auto& speaker = saved["entities"].back();
        Check(speaker["radius"].is_number() && speaker["loop"].is_boolean() &&
                  speaker["volume"] == 0.7 && !speaker.contains("halfExtent"),
              "Point sounds must preserve typed fields without a trigger volume");
        constexpr std::size_t speakerEmitter = 1;
        Check(scene.Reload(systems, renderer) && !audio.IsPlaying(speakerEmitter) &&
                  scene.GetEditableTransform("speaker")->position == transform.position,
              "The sound must start silent at its saved position");

        const auto send = [&](const char* input, bool playing)
        {
            Check(scene.SendInput("speaker", input),
                  "Ambient sound did not accept its I/O command");
            scene.Tick({});
            Check(audio.IsPlaying(speakerEmitter) == playing,
                  "Ambient sound has the wrong playback state");
        };
        send("PlaySound", true);
        send("StopSound", false);
        send("ToggleSound", true);
        send("ToggleSound", false);
        send("PlaySound", true);
        Check(scene.Reload(systems, renderer) && !audio.IsPlaying(speakerEmitter),
              "Reload must discard the previous sound and apply the initial state");
    }

    void TestTransformEditing(const std::filesystem::path& demo, const std::filesystem::path& dir)
    {
        const auto path = CopyDoorDemo(demo, dir);
        SystemRegistry systems;
        auto& scene = static_cast<LevelScene&>(systems.Register<IScene, LevelScene>(path));
        auto& renderer = systems.Register<IRenderer, NullRenderer>();
        Check(systems.Initialize(), "Could not start the editing fixture");
        const auto close = [](float lhs, float rhs) { return std::abs(lhs - rhs) < 0.0001f; };
        const auto authored = LoadLevel(path);

        auto button = scene.GetEditableTransform("wall_button").value();
        button.position[0] += 0.32f;
        button.yaw = 1.5707963f;
        button.scale = {2.0f, 1.5f, 0.5f};
        scene.SetEntityTransform("wall_button", button);
        const auto verifyButton = [&]
        {
            const auto frame = scene.GetFrame({640, 480});
            Check(std::ranges::any_of(frame.instances,
                                      [&](const auto& instance)
                                      {
                                          return instance.transform.position == button.position &&
                                                 instance.transform.scale == button.scale &&
                                                 close(instance.transform.yaw, button.yaw);
                                      }),
                  "Button render instances did not receive the edit");
            std::vector<DebugBox> boxes;
            scene.CollectDebugBoxes(boxes);
            const auto box = std::ranges::find(boxes, DebugBoxKind::Button, &DebugBox::kind);
            Check(box != boxes.end() && close(box->minimum[0], button.position[0] - 0.05f) &&
                      close(box->maximum[2], button.position[2] + 0.36f),
                  "Button interaction bounds did not follow rotation and scale");
        };
        verifyButton();

        Check(scene.SendInput("lift_gate", "open"), "Could not open the door");
        scene.Tick({.deltaSeconds = 3.0f});
        auto door = scene.GetEditableTransform("lift_gate").value();
        door.position[0] = 0.25f;
        door.pitch = 0.2f;
        door.scale[1] = 0.9f;
        scene.SetEntityTransform("lift_gate", door);
        const auto instance = authored.doors.front().firstInstance;
        const auto openPosition = scene.GetFrame({640, 480}).instances[instance].transform.position;
        Check(close(openPosition[0], 0.25f) && close(openPosition[1], 2.60f) &&
                  scene.GetEditableTransform("lift_gate")->position == door.position,
              "Editing an open door must preserve animation and keep a closed base pose");

        auto start = scene.GetEditableTransform("entrance").value();
        start.position[0] = 0.15f;
        start.yaw = 0.2f;
        scene.SetEntityTransform("entrance", start);
        Check(scene.HasUnsavedChanges(), "Live edits should mark the level as dirty");

        auto invalid = button;
        invalid.scale[0] = 0.0f;
        bool rejected = false;
        try
        {
            scene.SetEntityTransform("wall_button", invalid);
        }
        catch (const std::runtime_error&)
        {
            rejected = true;
        }
        Check(rejected, "The editor accepted a zero scale");
        verifyButton();

        const auto readDocument = [&]
        {
            std::ifstream file(path);
            return nlohmann::json::parse(file);
        };
        auto external = readDocument();
        Check(!external["entities"][2].contains("transform"), "An unsaved edit reached the disk");
        external["notes"] = "external edit";
        std::ofstream(path) << external;
        scene.SaveLevel();
        const auto saved = readDocument();
        Check(!scene.HasUnsavedChanges() && saved["notes"] == "external edit" &&
                  saved["entities"][2]["onUse"] == external["entities"][2]["onUse"],
              "Save must preserve unrelated JSON fields");
        Check(scene.Reload(systems, renderer) && !scene.HasUnsavedChanges(),
              "Saved level did not reload");
        verifyButton();
        const auto frame = scene.GetFrame({640, 480});
        const auto& closed = frame.instances[instance].transform;
        const auto eye = EyePosition(frame.camera);
        Check(closed.position == door.position && close(closed.pitch, door.pitch) &&
                  closed.scale == door.scale && close(eye[0], start.position[0]),
              "Reload did not restore the authored door and spawn transforms");
    }
} // namespace

int main(int argc, char** argv)
{
    try
    {
        if (argc == 4 && std::string_view(argv[1]) == "--animation")
        {
            TestAnimationDemo(argv[2], argv[3]);
            return 0;
        }
        Check(argc == 3, "Expected a demo level and a fixture directory");
        if (std::string_view(argv[1]) == "--movement")
        {
            TestMovementDemo(argv[2]);
            return 0;
        }
        TestCollisionQueries();
        TestCharacterMovement();
        TestDoor(argv[1]);
        TestWalkThroughGate(argv[1]);
        TestDemoButton(argv[1]);
        TestGateWaitsForPlayer(argv[1]);
        const auto directory = std::filesystem::path(argv[2]);
        std::filesystem::create_directories(directory);
        TestSessionSave(argv[1], directory / "session-save");
        TestNamedTarget(argv[1], directory / "two_doors.json");
        TestButtonOcclusion(argv[1], directory / "two_buttons.json");
        TestReload(directory / "reload.json");
        TestDoorDemoResources(argv[1], directory / "resource-reload");
        TestTransformEditing(argv[1], directory / "transform-edit");
        TestIoEditing(argv[1], directory / "io-edit");
        TestIoStructureEditing(argv[1], directory / "io-structure-edit");
        TestEntityEditing(argv[1], directory / "entity-edit");
        TestEntityRenaming(argv[1], directory / "entity-rename");
        TestEntityDuplication(argv[1], directory / "entity-duplicate");
        TestEditHistory(argv[1], directory / "edit-history");
        TestViewportPicking(argv[1], directory / "viewport-picking");
        TestRegisteredEntity(argv[1], directory / "registered-entity");
        TestAmbientEntity(argv[1], directory / "ambient-entity");
        TestDoorEvents(argv[1], directory / "door-events");
        ExpectLevelError(directory / "duplicate.json",
                         R"([{"type":"spawn","name":"A","position":[0,0,0]},
                             {"type":"spawn","name":"A","position":[1,0,0]}])",
                         "Duplicate entity name");
        ExpectLevelError(directory / "missing_target.json",
                         R"([{"type":"trigger","name":"plate","position":[0,0,0],
                              "halfExtent":[1,1,1],"onEnter":{"target":"missing","input":"open"}}])",
                         "onEnter.target does not name an input target");
        ExpectLevelError(directory / "missing_button_target.json",
                         R"([{"type":"button","name":"button","position":[0,0,0],
                              "halfExtent":[1,1,1],"onUse":{"target":"missing","input":"open"}}])",
                         "onUse.target does not name an input target");
        ExpectLevelError(directory / "invalid_relay_input.json",
                         R"([{"type":"relay","name":"timer",
                              "onTrigger":{"target":"timer","input":"open"}}])",
                         "onTrigger.input is unsupported by timer");
        ExpectLevelError(directory / "invalid_delay.json",
                         R"([{"type":"relay","name":"timer",
                              "onTrigger":[{"target":"timer","input":"trigger","delaySeconds":-1}]}])",
                         "onTrigger[0].delaySeconds must be nonnegative");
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
