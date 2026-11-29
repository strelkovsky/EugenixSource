#include "LevelScene.hpp"
#include "Core/SystemRegistry.hpp"
#include "FileSystem/IFileSystem.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace Eugenix
{
    namespace
    {
        bool Contains(const AxisAlignedBox& box, const std::array<float, 3>& point)
        {
            for (std::size_t axis = 0; axis < point.size(); ++axis)
            {
                if (point[axis] < box.minimum[axis] || point[axis] > box.maximum[axis])
                    return false;
            }
            return true;
        }

        std::optional<double> SegmentEntry(const AxisAlignedBox& box,
                                           const std::array<float, 3>& from,
                                           const std::array<float, 3>& to)
        {
            double enter = 0.0;
            double leave = 1.0;
            for (std::size_t axis = 0; axis < from.size(); ++axis)
            {
                const double start = from[axis];
                const double step = static_cast<double>(to[axis]) - start;
                const double minimum = box.minimum[axis] - start;
                const double maximum = box.maximum[axis] - start;
                if (step == 0.0)
                {
                    if (minimum > 0.0 || maximum < 0.0)
                        return std::nullopt;
                    continue;
                }
                const double firstPlane = minimum / step;
                const double lastPlane = maximum / step;
                const auto [first, last] = std::minmax(firstPlane, lastPlane);
                enter = std::max(enter, first);
                leave = std::min(leave, last);
                if (enter > leave)
                    return std::nullopt;
            }
            return enter;
        }
    } // namespace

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
        colliders_ = level_.colliders;
        for (std::size_t i = 0; i < level_.doors.size(); ++i)
        {
            if (const auto& bounds = level_.doors[i].collider)
            {
                doors_[i].colliderIndex = colliders_.size();
                colliders_.push_back(*bounds);
            }
        }
        if (level_.player)
        {
            player_.emplace(*level_.camera.position, *level_.player);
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
        pendingInputs_.clear();
        simulationSeconds_ = 0.0;
        level_ = {};
    }

    const SceneAssets& LevelScene::GetAssets() const noexcept
    {
        return level_.assets;
    }

    void LevelScene::CheckTriggers(const std::array<float, 3>& position,
                                   const std::array<float, 3>& initialPosition,
                                   double elapsed)
    {
        const auto from = previousTriggerPosition_.value_or(initialPosition);
        for (const auto& trigger : level_.triggers)
        {
            // Проверяем весь отрезок движения, чтобы не пропустить узкую область между тиками.
            if (previousTriggerPosition_ && Contains(trigger.bounds, from))
                continue;
            if (const auto entry = SegmentEntry(trigger.bounds, from, position))
                EmitOutputs(trigger.onEnter, simulationSeconds_ + elapsed * *entry);
        }
        previousTriggerPosition_ = position;
    }

    void LevelScene::UseButton(double at)
    {
        if (level_.buttons.empty())
            return;
        constexpr float reach = 2.0f;
        const auto& eye = camera_.GetFreePosition();
        const auto forward = camera_.GetFreeForward();
        auto end = eye;
        for (std::size_t axis = 0; axis < end.size(); ++axis)
            end[axis] += reach * forward[axis];

        // Ближайший твёрдый объём ограничивает луч. Кнопка может касаться его поверхности.
        double limit = 1.0;
        for (const auto& collider : colliders_)
        {
            if (const auto hit = SegmentEntry(collider, eye, end))
                limit = std::min(limit, *hit);
        }
        const LevelButton* closest = nullptr;
        for (const auto& button : level_.buttons)
        {
            const auto hit = SegmentEntry(button.bounds, eye, end);
            if (hit && (*hit < limit || (*hit == limit && !closest)))
            {
                closest = &button;
                limit = *hit;
            }
        }
        // Луч строится по положению камеры в конце тика.
        if (closest)
            EmitOutputs(closest->onUse, at);
    }

    bool LevelScene::SendInput(std::string_view target, std::string_view input)
    {
        const auto entity = level_.targets.find(std::string(target));
        if (entity == level_.targets.end())
            return false;
        const auto command = FindLevelInput(entity->second.kind, input);
        if (!command)
            return false;
        pendingInputs_.emplace(simulationSeconds_, PendingInput{entity->second, *command});
        return true;
    }

    void LevelScene::EmitOutputs(std::span<const LevelOutput> outputs, double at)
    {
        // События с одинаковым временем выполняются в порядке постановки в очередь.
        for (const auto& output : outputs)
            pendingInputs_.emplace(at + output.delaySeconds,
                                   PendingInput{output.target, output.input});
    }

    void LevelScene::DispatchInputs(double until)
    {
        // Ограничиваем каскад, чтобы зацикленные реле не остановили симуляцию.
        constexpr std::size_t maxInputsPerTick = 4096;
        for (std::size_t count = 0;
             !pendingInputs_.empty() && pendingInputs_.begin()->first <= until;
             ++count)
        {
            if (count == maxInputsPerTick)
                throw std::runtime_error(
                    "Entity I/O exceeded 4096 inputs in a tick. Check relay loops");
            const auto event = pendingInputs_.begin();
            const auto [at, command] = *event;
            pendingInputs_.erase(event);
            const auto index = command.target.index;
            if (command.target.kind == LevelTargetKind::Relay)
            {
                EmitOutputs(level_.relays[index].onTrigger, at);
                continue;
            }

            // До команды дверь движется в прежнем направлении, после неё может развернуться.
            UpdateDoor(index, at);
            auto& state = doors_[index];
            if (command.input == LevelInput::Toggle)
                state.opening = !state.opening;
            else
                state.opening = command.input == LevelInput::Open;
        }
    }

    void LevelScene::UpdateDoor(std::size_t index, double until)
    {
        auto& state = doors_[index];
        const auto& door = level_.doors[index];
        const double elapsed = until - state.updatedAt;
        state.updatedAt = until;
        const double step = elapsed / door.openSeconds;
        const double progress =
            std::clamp(state.progress + (state.opening ? step : -step), 0.0, 1.0);
        if (progress == state.progress)
            return;
        const auto fraction = static_cast<float>(progress * progress * (3.0 - 2.0 * progress));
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
            if (player_)
            {
                const auto playerBounds = player_->GetBounds();
                // Дверь ждёт, если её движение пересекло бы объём игрока.
                if (Overlaps(next, playerBounds) || SweepBox(collider, displacement, playerBounds))
                    return;
            }
            collider = next;
        }
        state.progress = progress;
        // Все примитивы двери используют одно смещение и сохраняют свои матрицы glTF.
        for (std::size_t instance = door.firstInstance;
             instance < door.firstInstance + door.instanceCount;
             ++instance)
            level_.instances[instance].transform.position = position;
    }

    void LevelScene::Tick(const SceneTickInput& input)
    {
        const double elapsed = std::max(0.0f, input.deltaSeconds);
        const double until = simulationSeconds_ + elapsed;
        const auto initialPosition =
            player_ ? player_->GetFeetPosition() : camera_.GetFreePosition();
        camera_.Tick(input.camera, input.deltaSeconds, player_ ? &*player_ : nullptr, colliders_);
        // Для ходьбы проверяем ноги, для летающей камеры её координаты.
        if (input.camera.mode == CameraMode::Free)
        {
            CheckTriggers(player_ ? player_->GetFeetPosition() : camera_.GetFreePosition(),
                          initialPosition,
                          elapsed);
            if (input.camera.usePressed)
                UseButton(until);
        }
        DispatchInputs(until);
        for (std::size_t index = 0; index < doors_.size(); ++index)
            UpdateDoor(index, until);
        simulationSeconds_ = until;
    }

    SceneFrame LevelScene::GetFrame(RHI::Extent2D extent) const
    {
        return {level_.instances,
                camera_.GetCamera(extent),
                level_.directionalLight,
                level_.pointLight};
    }
} // namespace Eugenix
