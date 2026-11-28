#include "LevelScene.hpp"
#include "Core/SystemRegistry.hpp"
#include "FileSystem/IFileSystem.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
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
        previousTriggerPosition_.reset();
        if (level_.player)
        {
            player_.emplace(*level_.camera.position, *level_.player);
            colliders_ = level_.colliders;
            for (std::size_t i = 0; i < level_.doors.size(); ++i)
            {
                if (const auto& bounds = level_.doors[i].collider)
                {
                    doors_[i].colliderIndex = colliders_.size();
                    colliders_.push_back(*bounds);
                }
            }
            const auto playerBounds = player_->GetBounds();
            if (std::any_of(colliders_.begin(),
                            colliders_.end(),
                            [&](const auto& box) { return Overlaps(playerBounds, box); }))
                throw std::runtime_error("Player spawn overlaps a solid collider");
        }
        return true;
    }

    void LevelScene::Shutdown() noexcept
    {
        doors_.clear();
        colliders_.clear();
        player_.reset();
        previousTriggerPosition_.reset();
        level_ = {};
    }

    const SceneAssets& LevelScene::GetAssets() const noexcept
    {
        return level_.assets;
    }

    void LevelScene::CheckTriggers(const std::array<float, 3>& position,
                                   const std::array<float, 3>& initialPosition)
    {
        const auto from = previousTriggerPosition_.value_or(initialPosition);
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
            if (enter <= leave && (!previousTriggerPosition_ || !insideAtStart))
            {
                auto& state = doors_[trigger.targetDoor];
                const float crossing = static_cast<float>(enter);
                state.activationFraction =
                    state.openRequested ? std::min(state.activationFraction, crossing) : crossing;
                state.openRequested = true;
            }
        }
        previousTriggerPosition_ = position;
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
            const float progress = std::min(1.0f, state.progress + openingTime / door.openSeconds);
            state.activationFraction = 0.0f;
            const float fraction = progress * progress * (3.0f - 2.0f * progress);
            std::array<float, 3> position;
            for (std::size_t axis = 0; axis < position.size(); ++axis)
                position[axis] =
                    std::lerp(door.closedPosition[axis], door.openPosition[axis], fraction);
            if (state.colliderIndex)
            {
                auto& collider = colliders_[*state.colliderIndex];
                const auto& oldPosition = level_.instances[door.firstInstance].transform.position;
                std::array<float, 3> displacement;
                AxisAlignedBox next;
                for (std::size_t axis = 0; axis < position.size(); ++axis)
                {
                    displacement[axis] = position[axis] - oldPosition[axis];
                    const float offset = position[axis] - door.closedPosition[axis];
                    next.minimum[axis] = door.collider->minimum[axis] + offset;
                    next.maximum[axis] = door.collider->maximum[axis] + offset;
                }
                const auto playerBounds = player_->GetBounds();
                // Дверь ждёт, если её движение пересекло бы объём игрока.
                if (Overlaps(next, playerBounds) || SweepBox(collider, displacement, playerBounds))
                    continue;
                collider = next;
            }
            state.progress = progress;
            // Все примитивы двери используют одно смещение и сохраняют свои матрицы glTF.
            for (std::size_t index = door.firstInstance;
                 index < door.firstInstance + door.instanceCount;
                 ++index)
                level_.instances[index].transform.position = position;
        }
    }

    SceneFrame LevelScene::Update(const SceneFrameInput& input)
    {
        const auto initialFeet = player_ ? player_->GetFeetPosition() : std::array<float, 3>{};
        const auto view = camera_.Update(input, player_ ? &*player_ : nullptr, colliders_);
        // Для ходьбы проверяем ноги, для летающей камеры её координаты.
        if (input.camera.mode == CameraMode::Free)
        {
            if (player_)
                CheckTriggers(player_->GetFeetPosition(), initialFeet);
            else if (const auto& position = camera_.GetFreePosition())
                CheckTriggers(*position, level_.camera.position.value_or(*position));
        }
        UpdateDoors(input.deltaSeconds);
        return {level_.instances, view, level_.directionalLight, level_.pointLight};
    }
} // namespace Eugenix
