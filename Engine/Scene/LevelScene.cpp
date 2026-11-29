#include "LevelScene.hpp"
#include "Core/SystemRegistry.hpp"
#include "FileSystem/FileIO.hpp"
#include "Graphics/IRenderer.hpp"
#include "LevelDocument.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace Eugenix
{
    namespace
    {
        float DoorFraction(double progress)
        {
            return static_cast<float>(progress * progress * (3.0 - 2.0 * progress));
        }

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

    LevelScene::LevelScene(std::filesystem::path path,
                           std::filesystem::path environmentOverride,
                           LogFunction log)
        : path_(std::move(path)), environmentOverride_(std::move(environmentOverride)), log_(log)
    {
    }

    bool LevelScene::Initialize(SystemRegistry& systems)
    {
        files_ = systems.TryGet<IFileSystem>();
        InitializeLevel(LoadLevel(path_, environmentOverride_, files_));
        if (log_)
        {
            const auto label = path_.generic_u8string();
            log_(LogLevel::Info, "Level", "Loaded " + std::string(label.begin(), label.end()));
        }
        return true;
    }

    void LevelScene::InitializeLevel(LoadedLevel level)
    {
        level_ = std::move(level);
        editedEntities_.reserve(level_.entities.size());
        editedIoSources_.reserve(level_.entities.size());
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
    }

    void LevelScene::Shutdown() noexcept
    {
        doors_.clear();
        colliders_.clear();
        player_.reset();
        previousTriggerPosition_.reset();
        lastUseRay_.reset();
        pendingInputs_.clear();
        editedEntities_.clear();
        editedIoSources_.clear();
        entityDraft_.reset();
        files_ = nullptr;
        simulationSeconds_ = 0.0;
        level_ = {};
    }

    const SceneAssets& LevelScene::GetAssets() const noexcept
    {
        return level_.assets;
    }

    bool LevelScene::Reload(SystemRegistry& systems, IRenderer& renderer)
    {
        LevelScene replacement(path_, environmentOverride_, log_);
        replacement.Initialize(systems);
        // Пока CPU- и GPU-ресурсы не готовы, текущая сцена остаётся доступной.
        renderer.ReplaceSceneAssets(replacement.GetAssets());
        static_assert(std::is_nothrow_move_assignable_v<LevelScene>);
        *this = std::move(replacement);
        return true;
    }

    void LevelScene::CollectDebugBoxes(std::vector<DebugBox>& boxes) const
    {
        for (std::size_t i = 0; i < colliders_.size(); ++i)
        {
            const auto kind =
                i < level_.colliders.size() ? DebugBoxKind::Solid : DebugBoxKind::Door;
            boxes.push_back({colliders_[i].minimum, colliders_[i].maximum, kind});
        }
        for (const auto& trigger : level_.triggers)
            boxes.push_back(
                {trigger.bounds.minimum, trigger.bounds.maximum, DebugBoxKind::Trigger});
        for (const auto& button : level_.buttons)
            boxes.push_back({button.bounds.minimum, button.bounds.maximum, DebugBoxKind::Button});
        if (player_)
        {
            const auto box = player_->GetBounds();
            boxes.push_back({box.minimum, box.maximum, DebugBoxKind::Player});
        }
    }

    std::optional<DebugUseRay> LevelScene::GetDebugUseRay() const
    {
        return lastUseRay_;
    }

    LevelInspection LevelScene::InspectLevel() const
    {
        if (entityDraft_)
            return entityDraft_->scene->InspectLevel();
        LevelInspection result{.entities = level_.entities};
        for (std::size_t source = 0; source < level_.entities.size(); ++source)
        {
            const auto* event = LevelOutputEvent(level_.entities[source].kind);
            if (!event)
                continue;
            for (const auto& output : EntityOutputs(level_, source))
                result.connections.push_back({source,
                                              output.target.entityIndex,
                                              event,
                                              LevelInputName(output.input),
                                              output.delaySeconds});
        }
        // Дверь может сдвинуться после загрузки, поэтому читаем её текущее положение.
        for (const auto& door : level_.doors)
            result.entities[door.entityIndex].transform =
                level_.instances[door.firstInstance].transform;
        return result;
    }

    std::optional<Transform> LevelScene::GetEditableTransform(std::string_view name) const
    {
        if (entityDraft_)
            return entityDraft_->scene->GetEditableTransform(name);
        const auto& entities = level_.entities;
        const auto entity = std::ranges::find(entities, name, &InspectionEntity::name);
        return entity == entities.end() ? std::nullopt : entity->transform;
    }

    void LevelScene::SetEntityTransform(std::string_view name, Transform transform)
    {
        if (entityDraft_)
            return entityDraft_->scene->SetEntityTransform(name, transform);
        const auto& entities = level_.entities;
        const auto entity = std::ranges::find(entities, name, &InspectionEntity::name);
        if (entity == entities.end() || !entity->transform)
            throw std::runtime_error("Entity has no editable transform");
        const auto& previous = *entity->transform;
        if (transform.position == previous.position && transform.scale == previous.scale &&
            transform.yaw == previous.yaw && transform.pitch == previous.pitch)
            return;
        const auto index = static_cast<std::size_t>(entity - entities.begin());
        const auto* door = entity->kind == InspectionEntityKind::Door
                               ? &doors_[level_.placements[index].objectIndex]
                               : nullptr;
        const auto occupied = player_ ? std::optional{player_->GetBounds()} : std::nullopt;
        const auto movingBounds = ApplyEntityTransform(level_,
                                                       index,
                                                       transform,
                                                       door ? DoorFraction(door->progress) : 0.0f,
                                                       occupied ? &*occupied : nullptr);
        if (door && door->colliderIndex)
            colliders_[*door->colliderIndex] = *movingBounds;
        if (std::ranges::find(editedEntities_, index) == editedEntities_.end())
            editedEntities_.push_back(index);
    }

    std::pair<std::size_t, std::size_t> LevelScene::LocateConnection(std::size_t index) const
    {
        for (std::size_t source = 0; source < level_.entities.size(); ++source)
        {
            if (!LevelOutputEvent(level_.entities[source].kind))
                continue;
            const auto count = EntityOutputs(level_, source).size();
            if (index < count)
                return {source, index};
            index -= count;
        }
        throw std::out_of_range("I/O connection index is out of range");
    }

    LevelOutput LevelScene::MakeOutput(std::string_view target,
                                       std::string_view input,
                                       float delaySeconds) const
    {
        if (!std::isfinite(delaySeconds) || delaySeconds < 0.0f)
            throw std::runtime_error("Delay must be finite and nonnegative");
        const auto entity = level_.targets.find(std::string(target));
        if (entity == level_.targets.end())
            throw std::runtime_error("Entity does not accept I/O inputs: " + std::string(target));
        const auto command = FindLevelInput(entity->second.kind, input);
        if (!command)
            throw std::runtime_error("Unsupported input for " + std::string(target) + ": " +
                                     std::string(input));
        return {entity->second, *command, delaySeconds, std::nullopt};
    }

    void LevelScene::MarkIoEdited(std::size_t source)
    {
        if (std::ranges::find(editedIoSources_, source) == editedIoSources_.end())
            editedIoSources_.push_back(source);
    }

    void LevelScene::SetConnection(std::size_t index,
                                   std::string_view target,
                                   std::string_view input,
                                   float delaySeconds)
    {
        if (entityDraft_)
            return entityDraft_->scene->SetConnection(index, target, input, delaySeconds);
        auto replacement = MakeOutput(target, input, delaySeconds);
        const auto [source, slot] = LocateConnection(index);
        auto& output = EntityOutputs(level_, source)[slot];
        if (output.target.entityIndex == replacement.target.entityIndex &&
            output.input == replacement.input && output.delaySeconds == replacement.delaySeconds)
            return;

        // Поставленные в очередь команды уже содержат прежние цель и время.
        replacement.savedIndex = output.savedIndex;
        output = replacement;
        MarkIoEdited(source);
    }

    void LevelScene::AddConnection(std::size_t source,
                                   std::string_view target,
                                   std::string_view input,
                                   float delaySeconds)
    {
        if (entityDraft_)
            return entityDraft_->scene->AddConnection(source, target, input, delaySeconds);
        if (!LevelOutputEvent(level_.entities.at(source).kind))
            throw std::runtime_error("Entity has no I/O output event");
        EntityOutputs(level_, source).push_back(MakeOutput(target, input, delaySeconds));
        MarkIoEdited(source);
    }

    void LevelScene::RemoveConnection(std::size_t index)
    {
        if (entityDraft_)
            return entityDraft_->scene->RemoveConnection(index);
        const auto [source, slot] = LocateConnection(index);
        auto& outputs = EntityOutputs(level_, source);
        outputs.erase(outputs.begin() + static_cast<std::ptrdiff_t>(slot));
        MarkIoEdited(source);
    }

    bool LevelScene::CanEditEntities() const noexcept
    {
        return true;
    }

    bool LevelScene::NeedsEntityReload() const noexcept
    {
        return entityDraft_.has_value();
    }

    const InspectionEntity& LevelScene::EditableEntity(std::string_view name) const
    {
        const auto& entities =
            entityDraft_ ? entityDraft_->scene->level_.entities : level_.entities;
        const auto found = std::ranges::find(entities, name, &InspectionEntity::name);
        if (found == entities.end())
            throw std::runtime_error("Entity is missing: " + std::string(name));
        return *found;
    }

    template <typename Edit> void LevelScene::StageEntityChange(Edit edit)
    {
        auto diskDocument =
            entityDraft_ ? std::vector<std::uint8_t>{} : ReadWholeFile(path_, files_);
        auto& editor = entityDraft_ ? *entityDraft_->scene : *this;
        const auto& base = entityDraft_ ? entityDraft_->document : diskDocument;
        auto document =
            ApplyLevelEdits(base, editor.level_, editor.editedEntities_, editor.editedIoSources_);
        edit(document);

        // Проверяем весь черновик загрузчиком. Игровая сцена переключится при reload.
        auto data = SerializeLevel(document);
        auto replacement = std::make_unique<LevelScene>(path_, environmentOverride_);
        replacement->InitializeLevel(LoadLevelDocument(data, path_, environmentOverride_, files_));
        if (entityDraft_)
        {
            entityDraft_->scene = std::move(replacement);
            entityDraft_->document = std::move(data);
            entityDraft_->unsaved = true;
        }
        else
            entityDraft_.emplace(
                EntityDraft{std::move(replacement), std::move(data), std::move(diskDocument)});
    }

    void LevelScene::AddEntity(const LevelEntityCreation& creation)
    {
        StageEntityChange([&](auto& document) { InsertLevelEntity(document, creation); });
    }

    void LevelScene::RemoveEntity(std::string_view name)
    {
        const auto& entity = EditableEntity(name);
        StageEntityChange([&](auto& document) { EraseLevelEntity(document, entity); });
    }

    void LevelScene::RenameEntity(std::string_view name, std::string_view newName)
    {
        const auto& entity = EditableEntity(name);
        if (entity.name != newName)
            StageEntityChange([&](auto& document)
                              { RenameLevelEntity(document, entity, newName); });
    }

    std::string LevelScene::DuplicateEntity(std::string_view name)
    {
        const auto& entity = EditableEntity(name);
        std::string copyName;
        StageEntityChange([&](auto& document)
                          { copyName = DuplicateLevelEntity(document, entity); });
        return copyName;
    }

    bool LevelScene::HasUnsavedChanges() const noexcept
    {
        if (entityDraft_)
            return entityDraft_->unsaved || entityDraft_->scene->HasUnsavedChanges();
        return !editedEntities_.empty() || !editedIoSources_.empty();
    }

    void LevelScene::SaveLevel()
    {
        if (!HasUnsavedChanges())
            return;
        if (entityDraft_)
        {
            auto& draft = *entityDraft_;
            auto& editor = *draft.scene;
            const auto document = ApplyLevelEdits(
                draft.document, editor.level_, editor.editedEntities_, editor.editedIoSources_);
            auto data = SerializeLevel(document);
            auto diskDocument = data;
            if (ReadWholeFile(path_, files_) != draft.diskDocument)
                throw std::runtime_error("Level changed on disk. Reload before editing entities");
            WriteWholeFileAtomic(path_, data, files_);
            draft.document = std::move(data);
            draft.diskDocument = std::move(diskDocument);
            draft.unsaved = false;
            AcceptLevelIoEdits(editor.level_, editor.editedIoSources_);
            editor.editedEntities_.clear();
            editor.editedIoSources_.clear();
            return;
        }
        SaveLevelEdits(path_, files_, level_, editedEntities_, editedIoSources_);
        editedEntities_.clear();
        editedIoSources_.clear();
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
        constexpr float reach = 2.0f;
        const auto& eye = camera_.GetFreePosition();
        const auto forward = camera_.GetFreeForward();
        auto end = eye;
        for (std::size_t axis = 0; axis < end.size(); ++axis)
            end[axis] += reach * forward[axis];

        // Ближайший твёрдый объём ограничивает луч. Кнопка может касаться его поверхности.
        double limit = 1.0;
        auto result = DebugRayResult::Miss;
        for (const auto& collider : colliders_)
        {
            if (const auto hit = SegmentEntry(collider, eye, end); hit && *hit <= limit)
            {
                limit = *hit;
                result = DebugRayResult::Blocked;
            }
        }
        const LevelButton* closest = nullptr;
        for (const auto& button : level_.buttons)
        {
            const auto hit = SegmentEntry(button.bounds, eye, end);
            if (hit && (*hit < limit || (*hit == limit && !closest)))
            {
                closest = &button;
                limit = *hit;
                result = DebugRayResult::Button;
            }
        }
        // Луч строится по положению камеры в конце тика.
        if (closest)
            EmitOutputs(closest->onUse, at);
        // Отладка показывает результат того же пересечения, которое использует действие.
        for (std::size_t axis = 0; axis < end.size(); ++axis)
            end[axis] = std::lerp(eye[axis], end[axis], static_cast<float>(limit));
        lastUseRay_ = DebugUseRay{eye, end, result};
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
        const float fraction = DoorFraction(progress);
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
