#include "LevelScene.hpp"
#include "Core/SystemRegistry.hpp"
#include "FileSystem/IFileSystem.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace Eugenix
{
    LevelScene::LevelScene(std::filesystem::path path, std::filesystem::path environmentOverride)
        : path_(std::move(path)), environmentOverride_(std::move(environmentOverride))
    {
    }

    bool LevelScene::Initialize(SystemRegistry& systems)
    {
        level_ = LoadLevel(path_, environmentOverride_, systems.TryGet<IFileSystem>());
        camera_.Reset(level_.camera);
        doors_.assign(level_.doors.size(), {});
        previousCameraPosition_.reset();
        return true;
    }

    void LevelScene::Shutdown() noexcept
    {
        doors_.clear();
        previousCameraPosition_.reset();
        level_ = {};
    }

    const SceneAssets& LevelScene::GetAssets() const noexcept
    {
        return level_.assets;
    }

    void LevelScene::CheckTriggers(const std::array<float, 3>& position)
    {
        const auto from =
            previousCameraPosition_.value_or(level_.camera.position.value_or(position));
        for (const auto& trigger : level_.triggers)
        {
            bool insideAtStart = true;
            double enter = 0.0;
            double leave = 1.0;
            // Проверяем весь отрезок движения, чтобы не пропустить узкую область между кадрами.
            for (std::size_t axis = 0; axis < position.size(); ++axis)
            {
                const double start = from[axis];
                const double step = static_cast<double>(position[axis]) - start;
                const double minimum = trigger.minimum[axis] - start;
                const double maximum = trigger.maximum[axis] - start;
                const bool withinAxis = minimum <= 0.0 && maximum >= 0.0;
                insideAtStart = insideAtStart && withinAxis;
                if (step != 0.0)
                {
                    const double first = minimum / step;
                    const double last = maximum / step;
                    enter = std::max(enter, std::min(first, last));
                    leave = std::min(leave, std::max(first, last));
                }
                else if (!withinAxis)
                {
                    enter = 1.0;
                    leave = 0.0;
                    break;
                }
                if (enter > leave)
                    break;
            }
            if (enter <= leave && (!previousCameraPosition_ || !insideAtStart))
            {
                auto& state = doors_[trigger.targetDoor];
                const float crossing = static_cast<float>(enter);
                state.activationFraction =
                    state.openRequested ? std::min(state.activationFraction, crossing) : crossing;
                state.openRequested = true;
            }
        }
        previousCameraPosition_ = position;
    }

    void LevelScene::UpdateDoors(float deltaSeconds)
    {
        const float elapsed = std::max(0.0f, deltaSeconds);
        for (std::size_t i = 0; i < doors_.size(); ++i)
        {
            auto& state = doors_[i];
            if (!state.openRequested || state.progress >= 1.0f)
                continue;
            const auto& door = level_.doors[i];
            // В кадре входа учитываем только время после пересечения границы триггера.
            const float openingTime = elapsed * (1.0f - state.activationFraction);
            state.progress = std::min(1.0f, state.progress + openingTime / door.openSeconds);
            state.activationFraction = 0.0f;
            const float fraction = state.progress * state.progress * (3.0f - 2.0f * state.progress);
            std::array<float, 3> position;
            for (std::size_t axis = 0; axis < position.size(); ++axis)
                position[axis] =
                    std::lerp(door.closedPosition[axis], door.openPosition[axis], fraction);
            // Все примитивы двери используют одно смещение и сохраняют свои матрицы glTF.
            for (std::size_t index = door.firstInstance;
                 index < door.firstInstance + door.instanceCount;
                 ++index)
                level_.instances[index].transform.position = position;
        }
    }

    SceneFrame LevelScene::Update(const SceneFrameInput& input)
    {
        const auto view = camera_.Update(input);
        // Орбитальная камера осматривает сцену. События уровня получает свободная камера.
        if (input.camera.mode == CameraMode::Free)
        {
            if (const auto& position = camera_.GetFreePosition())
                CheckTriggers(*position);
        }
        UpdateDoors(input.deltaSeconds);
        return {level_.instances, view, level_.directionalLight, level_.pointLight};
    }
} // namespace Eugenix
