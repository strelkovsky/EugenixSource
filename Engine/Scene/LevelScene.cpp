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
        constexpr std::size_t MaxEditHistory = 64;

        bool SameTransform(const Transform& lhs, const Transform& rhs)
        {
            return lhs.position == rhs.position && lhs.scale == rhs.scale && lhs.yaw == rhs.yaw &&
                   lhs.pitch == rhs.pitch;
        }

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

    } // namespace

    LevelScene::LevelScene(std::filesystem::path path,
                           std::filesystem::path environmentOverride,
                           LogFunction log,
                           const EntityClassRegistry* classes)
        : path_(std::move(path)), environmentOverride_(std::move(environmentOverride)), log_(log),
          classes_(classes)
    {
    }

    bool LevelScene::Initialize(SystemRegistry& systems)
    {
        PrepareLevel(systems);
        if (audio_)
            audio_->ReplaceEmitters(PrepareAudio(), GetAudioListener());
        LogLoaded();
        return true;
    }

    void LevelScene::PrepareLevel(SystemRegistry& systems)
    {
        files_ = systems.TryGet<IFileSystem>();
        audio_ = systems.TryGet<IAudioSystem>();
        savedDocument_ =
            std::make_shared<const std::vector<std::uint8_t>>(ReadWholeFile(path_, files_));
        InitializeLevel(
            LoadLevelDocument(*savedDocument_, path_, environmentOverride_, files_, classes_));
        undo_.reserve(MaxEditHistory);
        redo_.reserve(MaxEditHistory);
    }

    void LevelScene::LogLoaded() const
    {
        if (log_)
        {
            const auto label = path_.generic_u8string();
            log_(LogLevel::Info, "Level", "Loaded " + std::string(label.begin(), label.end()));
        }
    }

    void LevelScene::InitializeLevel(LoadedLevel level)
    {
        level_ = std::move(level);
        animations_.resize(level_.animatedModels.size());
        UpdateAnimationPoses(0);
        BuildMeshBounds();
        editedEntities_.reserve(level_.entities.size());
        editedIoSources_.reserve(level_.entities.size());
        camera_.Reset(level_.camera);
        doors_.assign(level_.doors.size(), {});
        previousTriggerPosition_.reset();
        touchingTriggers_.assign(level_.triggers.size(), false);
        collision_ = {};
        // Индексы первых коллайдеров совпадают с индексами кнопок. При равном попадании
        // кнопка на поверхности твёрдого объёма получает приоритет.
        for (const auto& button : level_.buttons)
            collision_.AddCollider(button.bounds, CollisionLayer::Interactable);
        for (const auto& bounds : level_.colliders)
            collision_.AddCollider(bounds, CollisionLayer::Solid);
        for (std::size_t i = 0; i < level_.doors.size(); ++i)
            if (const auto& bounds = level_.doors[i].collider)
                doors_[i].collider = collision_.AddCollider(*bounds, CollisionLayer::Solid);
        if (level_.player)
        {
            player_.emplace(*level_.camera.position, *level_.player);
            const auto playerBounds = player_->GetBounds();
            if (collision_.SweepBox(playerBounds, {}, CollisionLayer::Solid))
                throw std::runtime_error("Player spawn overlaps a solid collider");
            playerCollider_ = collision_.AddCollider(playerBounds, CollisionLayer::Character);
        }
    }

    void LevelScene::Shutdown() noexcept
    {
        if (audio_)
            audio_->ReplaceEmitters({}, {});
        audio_ = nullptr;
        doors_.clear();
        animations_.clear();
        collision_ = {};
        player_.reset();
        playerCollider_.reset();
        previousTriggerPosition_.reset();
        touchingTriggers_.clear();
        lastUseRay_.reset();
        lastUseHit_.reset();
        pendingInputs_.clear();
        pendingLevel_.reset();
        meshBounds_.clear();
        editedEntities_.clear();
        editedIoSources_.clear();
        entityDraft_.reset();
        savedDocument_.reset();
        undo_.clear();
        redo_.clear();
        SetEditGestureActive(false);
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
        ReplaceLevel(path_, systems, renderer);
        return true;
    }

    bool LevelScene::ApplyPendingLevelChange(SystemRegistry& systems, IRenderer& renderer)
    {
        auto pending = std::exchange(pendingLevel_, std::nullopt);
        if (!pending)
            return false;
        const auto reference =
            std::filesystem::path(std::u8string(pending->begin(), pending->end()));
        ReplaceLevel(ResolveFileReference(path_, reference), systems, renderer);
        return true;
    }

    void LevelScene::ReplaceLevel(const std::filesystem::path& path,
                                  SystemRegistry& systems,
                                  IRenderer& renderer)
    {
        LevelScene replacement(path, environmentOverride_, log_, classes_);
        replacement.PrepareLevel(systems);
        InstallLevel(std::move(replacement), renderer);
    }

    void LevelScene::InstallLevel(LevelScene&& replacement, IRenderer& renderer)
    {
        auto emitters = replacement.PrepareAudio();
        // Пока CPU- и GPU-ресурсы не готовы, текущая сцена остаётся доступной.
        renderer.ReplaceSceneAssets(replacement.GetAssets());
        // Старые звуки останавливаются только после успешной подготовки новой карты.
        if (replacement.audio_)
            replacement.audio_->ReplaceEmitters(std::move(emitters),
                                                replacement.GetAudioListener());
        static_assert(std::is_nothrow_move_assignable_v<LevelScene>);
        *this = std::move(replacement);
        LogLoaded();
    }

    void LevelScene::CollectDebugBoxes(std::vector<DebugBox>& boxes) const
    {
        for (const auto& box : level_.colliders)
            boxes.push_back({box.minimum, box.maximum, DebugBoxKind::Solid});
        for (const auto& door : doors_)
            if (door.collider)
            {
                const auto& box = collision_.GetBounds(*door.collider);
                boxes.push_back({box.minimum, box.maximum, DebugBoxKind::Door});
            }
        for (const auto& trigger : level_.triggers)
            boxes.push_back(
                {trigger.bounds.minimum, trigger.bounds.maximum, DebugBoxKind::Trigger});
        for (const auto& button : level_.buttons)
            boxes.push_back({button.bounds.minimum, button.bounds.maximum, DebugBoxKind::Button});
        if (playerCollider_)
        {
            const auto& box = collision_.GetBounds(*playerCollider_);
            boxes.push_back({box.minimum, box.maximum, DebugBoxKind::Player});
        }
        if (lastUseHit_)
            boxes.push_back(*lastUseHit_);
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
        for (std::size_t source = 0; source < level_.placements.size(); ++source)
            for (const auto& event : level_.placements[source].events)
                for (const auto& output : event.outputs)
                    result.connections.push_back({source,
                                                  output.target.entityIndex,
                                                  std::string(event.name),
                                                  std::string(output.input),
                                                  output.delaySeconds});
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
        auto& editor = EditingScene();
        const auto& entities = editor.level_.entities;
        const auto entity = std::ranges::find(entities, name, &InspectionEntity::name);
        if (entity == entities.end() || !entity->transform)
            throw std::runtime_error("Entity has no editable transform");
        if (SameTransform(transform, *entity->transform))
            return;
        const auto index = static_cast<std::size_t>(entity - entities.begin());
        auto before = PrepareEdit(true);
        editor.ApplyEditorTransform(index, transform);
        if (std::ranges::find(editor.editedEntities_, index) == editor.editedEntities_.end())
            editor.editedEntities_.push_back(index);
        CommitEdit(std::move(before));
    }

    void LevelScene::ApplyEditorTransform(std::size_t index, Transform transform)
    {
        const auto* door = level_.entities[index].kind == InspectionEntityKind::Door
                               ? &doors_[level_.placements[index].objectIndex]
                               : nullptr;
        const auto occupied = player_ ? std::optional{player_->GetBounds()} : std::nullopt;
        const auto movingBounds = ApplyEntityTransform(level_,
                                                       index,
                                                       transform,
                                                       door ? DoorFraction(door->progress) : 0.0f,
                                                       occupied ? &*occupied : nullptr);
        if (door && door->collider)
            collision_.SetBounds(*door->collider, *movingBounds);
        if (level_.entities[index].kind == InspectionEntityKind::Button)
        {
            const auto button = level_.placements[index].objectIndex;
            collision_.SetBounds(button, level_.buttons[button].bounds);
        }
        if (const auto emitter = level_.placements[index].audioEmitter; audio_ && emitter)
            audio_->SetEmitterPosition(*emitter, transform.position);
    }

    std::pair<LevelEventAddress, std::size_t> LevelScene::LocateConnection(std::size_t index) const
    {
        for (std::size_t source = 0; source < level_.placements.size(); ++source)
        {
            const auto& events = level_.placements[source].events;
            for (std::size_t event = 0; event < events.size(); ++event)
            {
                const auto count = events[event].outputs.size();
                if (index < count)
                    return {{source, event}, index};
                index -= count;
            }
        }
        throw std::out_of_range("I/O connection index is out of range");
    }

    LevelOutput LevelScene::MakeOutput(std::string_view target,
                                       std::string_view input,
                                       float delaySeconds,
                                       std::string_view parameter) const
    {
        if (!std::isfinite(delaySeconds) || delaySeconds < 0.0f)
            throw std::runtime_error("Delay must be finite and nonnegative");
        const auto entity = level_.targets.find(std::string(target));
        if (entity == level_.targets.end())
            throw std::runtime_error("Entity does not accept I/O inputs: " + std::string(target));
        const auto command = FindLevelInput(level_, entity->second, input);
        if (!command)
            throw std::runtime_error("Unsupported input for " + std::string(target) + ": " +
                                     std::string(input));
        ValidateInputParameter(level_, entity->second, *command, parameter);
        return {entity->second, *command, delaySeconds, std::nullopt, std::string(parameter)};
    }

    std::vector<std::string> LevelScene::GetConnectionParameters() const
    {
        const auto& editor = entityDraft_ ? *entityDraft_->scene : *this;
        std::vector<std::string> parameters;
        for (const auto& placement : editor.level_.placements)
            for (const auto& event : placement.events)
                for (const auto& output : event.outputs)
                    parameters.push_back(output.parameter);
        return parameters;
    }

    std::vector<std::string> LevelScene::GetAnimationClips(std::string_view name) const
    {
        const auto& level = entityDraft_ ? entityDraft_->scene->level_ : level_;
        const auto target = level.targets.find(std::string(name));
        if (target == level.targets.end())
            return {};
        const auto index = level.placements[target->second.entityIndex].animatedModel;
        if (!index)
            return {};
        const auto& model = level.animatedModels[*index];
        std::vector<std::string> names;
        for (const auto& clip : model.asset->clips)
            if (model.FindClip(clip.name))
                names.push_back(clip.name);
        return names;
    }

    void LevelScene::MarkIoEdited(LevelEventAddress source)
    {
        if (std::ranges::find(editedIoSources_, source) == editedIoSources_.end())
            editedIoSources_.push_back(source);
    }

    void LevelScene::SetConnection(std::size_t index,
                                   std::string_view target,
                                   std::string_view input,
                                   float delaySeconds)
    {
        auto& editor = EditingScene();
        const auto [source, slot] = editor.LocateConnection(index);
        const auto& output =
            editor.level_.placements[source.entity].events[source.event].outputs[slot];
        const std::string parameter = output.input == input ? output.parameter : std::string{};
        SetParameterizedConnection(index, target, input, delaySeconds, parameter);
    }

    void LevelScene::SetParameterizedConnection(std::size_t index,
                                                std::string_view target,
                                                std::string_view input,
                                                float delaySeconds,
                                                std::string_view parameter)
    {
        auto& editor = EditingScene();
        auto replacement = editor.MakeOutput(target, input, delaySeconds, parameter);
        const auto [source, slot] = editor.LocateConnection(index);
        auto& output = editor.level_.placements[source.entity].events[source.event].outputs[slot];
        if (output.target.entityIndex == replacement.target.entityIndex &&
            output.input == replacement.input && output.delaySeconds == replacement.delaySeconds &&
            output.parameter == replacement.parameter)
            return;

        auto before = PrepareEdit(true);
        // Очередь хранит собственную копию параметра и сохраняет первоначальное время команды.
        replacement.savedIndex = output.savedIndex;
        output = std::move(replacement);
        editor.MarkIoEdited(source);
        CommitEdit(std::move(before));
    }

    void LevelScene::AddConnection(std::size_t source,
                                   std::string_view target,
                                   std::string_view input,
                                   float delaySeconds)
    {
        const auto& events = EditingScene().level_.placements.at(source).events;
        if (events.empty())
            throw std::runtime_error("Entity has no I/O output event");
        AddOutputConnection(source, events.front().name, target, input, delaySeconds);
    }

    void LevelScene::AddOutputConnection(std::size_t source,
                                         std::string_view name,
                                         std::string_view target,
                                         std::string_view input,
                                         float delaySeconds)
    {
        AddParameterizedConnection(source, name, target, input, delaySeconds, {});
    }

    void LevelScene::AddParameterizedConnection(std::size_t source,
                                                std::string_view name,
                                                std::string_view target,
                                                std::string_view input,
                                                float delaySeconds,
                                                std::string_view parameter)
    {
        auto& editor = EditingScene();
        auto& events = editor.level_.placements.at(source).events;
        const auto event = std::ranges::find(events, name, &LevelOutputEventData::name);
        if (event == events.end())
            throw std::runtime_error("Unsupported I/O event: " + std::string(name));
        auto output = editor.MakeOutput(target, input, delaySeconds, parameter);
        auto before = PrepareEdit();
        event->outputs.push_back(std::move(output));
        editor.MarkIoEdited({source, static_cast<std::size_t>(event - events.begin())});
        CommitEdit(std::move(before));
    }

    void LevelScene::RemoveConnection(std::size_t index)
    {
        auto& editor = EditingScene();
        const auto [source, slot] = editor.LocateConnection(index);
        auto before = PrepareEdit();
        auto& outputs = editor.level_.placements[source.entity].events[source.event].outputs;
        outputs.erase(outputs.begin() + static_cast<std::ptrdiff_t>(slot));
        editor.MarkIoEdited(source);
        CommitEdit(std::move(before));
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

    LevelScene& LevelScene::EditingScene() noexcept
    {
        return entityDraft_ ? *entityDraft_->scene : *this;
    }

    std::unique_ptr<LevelScene> LevelScene::LoadEditorScene(const Document& document) const
    {
        auto scene = std::make_unique<LevelScene>(path_, environmentOverride_, nullptr, classes_);
        scene->InitializeLevel(
            LoadLevelDocument(*document, path_, environmentOverride_, files_, classes_));
        return scene;
    }

    LevelScene::EditState LevelScene::CaptureEditState()
    {
        auto& editor = EditingScene();
        EditState state;
        state.savedDocument = savedDocument_;
        auto base = savedDocument_;
        if (entityDraft_)
        {
            base = entityDraft_->document;
            state.draftDocument = base;
            state.draftDiskDocument = entityDraft_->diskDocument;
            state.draftUnsaved = entityDraft_->unsaved;
        }
        state.editedEntities = editor.editedEntities_;
        state.editedIoSources = editor.editedIoSources_;
        const auto document =
            ApplyLevelEdits(*base, editor.level_, state.editedEntities, state.editedIoSources);
        state.authoredDocument =
            std::make_shared<const std::vector<std::uint8_t>>(SerializeLevel(document));
        state.transforms.reserve(editor.level_.entities.size());
        for (std::size_t i = 0; i < editor.level_.entities.size(); ++i)
        {
            const auto& entity = editor.level_.entities[i];
            state.transforms.push_back(entity.transform);
            for (const auto& event : editor.level_.placements[i].events)
                state.outputs.push_back(event.outputs);
        }
        return state;
    }

    std::optional<LevelScene::EditState> LevelScene::PrepareEdit(bool groupable)
    {
        if (!groupable)
            SetEditGestureActive(false);
        if (editGestureRecorded_)
            return std::nullopt;
        return CaptureEditState();
    }

    void LevelScene::CommitEdit(std::optional<EditState> before)
    {
        redo_.clear();
        if (!before)
            return;
        if (undo_.size() == MaxEditHistory)
            undo_.erase(undo_.begin());
        undo_.push_back(std::move(*before));
        editGestureRecorded_ = editGestureActive_;
    }

    void LevelScene::SetEditGestureActive(bool active) noexcept
    {
        editGestureActive_ = active;
        if (!active)
            editGestureRecorded_ = false;
    }

    bool LevelScene::CanUndo() const noexcept
    {
        return !undo_.empty();
    }

    bool LevelScene::CanRedo() const noexcept
    {
        return !redo_.empty();
    }

    void LevelScene::Undo()
    {
        if (!CanUndo())
            return;
        SetEditGestureActive(false);
        auto current = CaptureEditState();
        RestoreEditState(undo_.back());
        redo_.push_back(std::move(current));
        undo_.pop_back();
    }

    void LevelScene::Redo()
    {
        if (!CanRedo())
            return;
        SetEditGestureActive(false);
        auto current = CaptureEditState();
        RestoreEditState(redo_.back());
        undo_.push_back(std::move(current));
        redo_.pop_back();
    }

    void LevelScene::ApplyEditTransforms(std::span<const std::optional<Transform>> transforms)
    {
        for (std::size_t i = 0; i < transforms.size(); ++i)
        {
            if (transforms[i] && !SameTransform(*transforms[i], *level_.entities[i].transform))
                ApplyEditorTransform(i, *transforms[i]);
        }
    }

    void LevelScene::RestoreEditState(EditState state)
    {
        if (state.savedDocument != savedDocument_)
        {
            // После сохранения прежние позиции строк I/O устаревают. Восстанавливаем JSON целиком.
            auto replacement = LoadEditorScene(state.authoredDocument);
            const bool unsaved = *state.authoredDocument != *savedDocument_;
            entityDraft_.emplace(EntityDraft{std::move(replacement),
                                             std::move(state.authoredDocument),
                                             savedDocument_,
                                             unsaved});
            return;
        }

        std::unique_ptr<LevelScene> replacement;
        auto* editor = this;
        if (state.draftDocument)
        {
            if (!entityDraft_ || state.draftDocument != entityDraft_->document)
                replacement = LoadEditorScene(state.draftDocument);
            editor = replacement ? replacement.get() : entityDraft_->scene.get();
        }
        state.editedEntities.reserve(editor->level_.entities.size());
        state.editedIoSources.reserve(editor->level_.entities.size());
        editor->ApplyEditTransforms(state.transforms);
        auto output = state.outputs.begin();
        for (auto& placement : editor->level_.placements)
            for (auto& event : placement.events)
                event.outputs = std::move(*output++);
        editor->editedEntities_ = std::move(state.editedEntities);
        editor->editedIoSources_ = std::move(state.editedIoSources);

        if (replacement)
            entityDraft_.emplace(EntityDraft{std::move(replacement),
                                             std::move(state.draftDocument),
                                             std::move(state.draftDiskDocument),
                                             state.draftUnsaved});
        else if (state.draftDocument)
            entityDraft_->unsaved = state.draftUnsaved;
        else
            entityDraft_.reset();
    }

    template <typename Edit> void LevelScene::StageEntityChange(Edit edit)
    {
        auto diskDocument =
            entityDraft_
                ? entityDraft_->diskDocument
                : std::make_shared<const std::vector<std::uint8_t>>(ReadWholeFile(path_, files_));
        auto& editor = EditingScene();
        const auto& base = entityDraft_ ? entityDraft_->document : diskDocument;
        auto document =
            ApplyLevelEdits(*base, editor.level_, editor.editedEntities_, editor.editedIoSources_);
        edit(document);

        // Проверяем весь черновик загрузчиком. Игровая сцена переключится при reload.
        auto data = std::make_shared<const std::vector<std::uint8_t>>(SerializeLevel(document));
        auto replacement = LoadEditorScene(data);
        auto before = PrepareEdit();
        entityDraft_.emplace(
            EntityDraft{std::move(replacement), std::move(data), std::move(diskDocument)});
        CommitEdit(std::move(before));
    }

    void LevelScene::AddEntity(const LevelEntityCreation& creation)
    {
        StageEntityChange([&](auto& document) { InsertLevelEntity(document, creation); });
    }

    void LevelScene::RemoveEntity(std::string_view name)
    {
        const auto& entity = EditableEntity(name);
        const auto* definition = GetEntityClass(name);
        StageEntityChange([&](auto& document)
                          { EraseLevelEntity(document, entity, definition, classes_); });
    }

    void LevelScene::RenameEntity(std::string_view name, std::string_view newName)
    {
        const auto& entity = EditableEntity(name);
        const auto* definition = GetEntityClass(name);
        if (entity.name != newName)
            StageEntityChange(
                [&](auto& document)
                { RenameLevelEntity(document, entity, newName, definition, classes_); });
    }

    std::string LevelScene::DuplicateEntity(std::string_view name)
    {
        const auto& entity = EditableEntity(name);
        const auto* definition = GetEntityClass(name);
        std::string copyName;
        StageEntityChange([&](auto& document)
                          { copyName = DuplicateLevelEntity(document, entity, definition); });
        return copyName;
    }

    std::span<const EntityClass* const> LevelScene::GetEntityClasses() const noexcept
    {
        return classes_ ? classes_->Classes() : std::span<const EntityClass* const>{};
    }

    const EntityClass* LevelScene::GetEntityClass(std::string_view name) const noexcept
    {
        const auto& level = entityDraft_ ? entityDraft_->scene->level_ : level_;
        const auto found = std::ranges::find(level.entities, name, &InspectionEntity::name);
        return found == level.entities.end()
                   ? nullptr
                   : level.placements[static_cast<std::size_t>(found - level.entities.begin())]
                         .entityClass;
    }

    std::vector<std::string> LevelScene::GetEntityProperties(std::string_view name) const
    {
        const auto& level = entityDraft_ ? entityDraft_->scene->level_ : level_;
        const auto& entity = EditableEntity(name);
        return level.placements[static_cast<std::size_t>(&entity - level.entities.data())]
            .properties;
    }

    void LevelScene::AddRegisteredEntity(std::string_view type,
                                         const LevelEntityCreation& placement,
                                         std::span<const std::string> properties)
    {
        const auto* definition = classes_ ? classes_->Find(type) : nullptr;
        if (!definition)
            throw std::runtime_error("Unknown registered entity class");
        const auto kind = definition->host == EntityHost::Point ? InspectionEntityKind::Point
                                                                : InspectionEntityKind::Trigger;
        if (placement.kind != kind)
            throw std::runtime_error("Entity placement does not match its class");
        StageEntityChange([&](auto& document)
                          { InsertLevelEntity(document, placement, definition, properties); });
    }

    void LevelScene::SetEntityProperties(std::string_view name,
                                         std::span<const std::string> properties)
    {
        const auto& entity = EditableEntity(name);
        const auto* definition = GetEntityClass(name);
        if (!definition)
            throw std::runtime_error("Entity has no registered properties");
        if (!std::ranges::equal(GetEntityProperties(name), properties))
            StageEntityChange(
                [&](auto& document)
                { SetLevelEntityProperties(document, entity, *definition, properties); });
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
        const auto diskDocument = ReadWholeFile(path_, files_);
        if (entityDraft_ && diskDocument != *entityDraft_->diskDocument)
            throw std::runtime_error("Level changed on disk. Reload before editing entities");
        auto& editor = EditingScene();
        const auto& base = entityDraft_ ? *entityDraft_->document : diskDocument;
        const auto document =
            ApplyLevelEdits(base, editor.level_, editor.editedEntities_, editor.editedIoSources_);
        auto data = std::make_shared<const std::vector<std::uint8_t>>(SerializeLevel(document));
        WriteWholeFileAtomic(path_, *data, files_);
        // Старые снимки не содержат внешних правок, объединённых при сохранении.
        if (diskDocument != *savedDocument_)
        {
            undo_.clear();
            redo_.clear();
        }
        savedDocument_ = data;
        if (entityDraft_)
        {
            entityDraft_->document = data;
            entityDraft_->diskDocument = std::move(data);
            entityDraft_->unsaved = false;
        }
        AcceptLevelIoEdits(editor.level_, editor.editedIoSources_);
        editor.editedEntities_.clear();
        editor.editedIoSources_.clear();
        SetEditGestureActive(false);
    }

    void LevelScene::CheckTriggers(const std::array<float, 3>& position,
                                   const std::array<float, 3>& initialPosition,
                                   double elapsed)
    {
        const auto from = previousTriggerPosition_.value_or(initialPosition);
        for (std::size_t i = 0; i < level_.triggers.size(); ++i)
        {
            const auto& trigger = level_.triggers[i];
            const bool wasTouching = touchingTriggers_[i];
            const bool touching = Contains(trigger.bounds, position);
            touchingTriggers_[i] = touching;
            const auto& placement = level_.placements[trigger.entityIndex];
            // Проверяем весь отрезок движения, чтобы не пропустить узкую область между тиками.
            const auto entry =
                wasTouching ? std::nullopt : SegmentEntry(trigger.bounds, from, position);
            if (entry)
            {
                const double at = simulationSeconds_ + elapsed * *entry;
                if (!placement.entityClass)
                    EmitOutputs(EntityOutputs(level_, trigger.entityIndex, "onEnter"), at);
                else if (!placement.entityClass->touchInput.empty())
                    pendingInputs_.emplace(at,
                                           PendingInput{{LevelTargetKind::Registered,
                                                         placement.objectIndex,
                                                         trigger.entityIndex},
                                                        placement.entityClass->touchInput});
            }
            if (!touching && (wasTouching || entry))
            {
                // Обратная трассировка даёт границу выхода даже при сквозном проходе за тик.
                const double exit =
                    1.0 - SegmentEntry(trigger.bounds, position, from).value_or(1.0);
                EmitOutputs(EntityOutputs(level_, trigger.entityIndex, EndTouchOutput),
                            simulationSeconds_ + elapsed * exit);
            }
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

        // Луч строится по положению камеры в конце тика.
        const auto hit =
            collision_.TraceRay(eye, end, CollisionLayer::Solid | CollisionLayer::Interactable);
        auto result = DebugRayResult::Miss;
        lastUseHit_.reset();
        if (hit)
        {
            if (hit->collider < level_.buttons.size())
            {
                result = DebugRayResult::Button;
                EmitOutputs(
                    EntityOutputs(level_, level_.buttons[hit->collider].entityIndex, "onUse"), at);
            }
            else
                result = DebugRayResult::Blocked;

            // Сохраняем точку и объём на момент попадания, в том числе для движущейся двери.
            for (std::size_t axis = 0; axis < end.size(); ++axis)
                end[axis] = std::lerp(eye[axis], end[axis], static_cast<float>(hit->fraction));
            const auto& box = collision_.GetBounds(hit->collider);
            lastUseHit_ = DebugBox{box.minimum, box.maximum, DebugBoxKind::TraceHit};
        }
        lastUseRay_ = DebugUseRay{eye, end, result};
    }

    bool LevelScene::SendInput(std::string_view target,
                               std::string_view input,
                               std::string_view parameter)
    {
        const auto entity = level_.targets.find(std::string(target));
        if (entity == level_.targets.end())
            return false;
        const auto command = FindLevelInput(level_, entity->second, input);
        if (!command)
            return false;
        try
        {
            ValidateInputParameter(level_, entity->second, *command, parameter);
        }
        catch (const std::runtime_error&)
        {
            return false;
        }
        pendingInputs_.emplace(simulationSeconds_,
                               PendingInput{entity->second, *command, std::string(parameter)});
        return true;
    }

    void LevelScene::EmitOutputs(std::span<const LevelOutput> outputs, double at)
    {
        // События с одинаковым временем выполняются в порядке постановки в очередь.
        for (const auto& output : outputs)
            pendingInputs_.emplace(at + output.delaySeconds,
                                   PendingInput{output.target, output.input, output.parameter});
    }

    void LevelScene::DispatchInputs(double until)
    {
        // Ограничиваем каскад, чтобы зацикленные реле не остановили симуляцию.
        constexpr std::size_t maxInputsPerTick = 4096;
        for (std::size_t count = 0;; ++count)
        {
            const auto event = pendingInputs_.begin();
            const bool hasInput = event != pendingInputs_.end() && event->first <= until;
            const auto animation = NextAnimationEvent(hasInput ? event->first : until);
            if (!hasInput && !animation)
                return;
            if (count == maxInputsPerTick)
                throw std::runtime_error(
                    "Entity I/O exceeded 4096 inputs in a tick. Check relay loops");
            // Команды с тем же временем могут остановить клип до отправки события.
            if (animation && (!hasInput || *animations_[*animation].nextEvent < event->first))
            {
                EmitAnimationEvent(*animation);
                continue;
            }
            const auto [at, command] = *event;
            pendingInputs_.erase(event);
            const auto index = command.target.index;
            if (command.target.kind == LevelTargetKind::Relay)
            {
                EmitOutputs(EntityOutputs(level_, command.target.entityIndex, "onTrigger"), at);
                continue;
            }
            if (command.target.kind == LevelTargetKind::Registered)
            {
                const auto& placement = level_.placements[command.target.entityIndex];
                const auto inputs = placement.entityClass->inputs;
                const auto handler =
                    std::ranges::find(inputs, command.input, &EntityInputDefinition::name);
                const auto action = handler->invoke(placement.properties);
                if (!action.nextLevel.empty())
                {
                    if (pendingLevel_)
                        continue;
                    pendingLevel_.emplace(action.nextLevel);
                }
                if (action.fireOutput && placement.entityClass->output)
                    EmitOutputs(EntityOutputs(level_,
                                              command.target.entityIndex,
                                              placement.entityClass->output),
                                at);
                if (action.audioCommand && audio_ && placement.audioEmitter)
                    audio_->Command(*placement.audioEmitter, *action.audioCommand);
                if (action.animationCommand && placement.animatedModel)
                    ControlAnimation(
                        *placement.animatedModel, *action.animationCommand, command.parameter, at);
                continue;
            }

            // До команды дверь движется в прежнем направлении, после неё может развернуться.
            UpdateDoor(index, at);
            auto& state = doors_[index];
            const bool opening =
                command.input == "toggle" ? !state.opening : command.input == "open";
            if (opening != state.opening)
                state.blockedClosing = false;
            state.opening = opening;
        }
    }

    void LevelScene::SetDoorMotor(std::size_t index, bool playing)
    {
        auto& state = doors_[index];
        if (state.motorPlaying == playing)
            return;
        state.motorPlaying = playing;
        const auto emitter = level_.placements[level_.doors[index].entityIndex].audioEmitter;
        if (audio_ && emitter)
            audio_->Command(*emitter, playing ? AudioCommand::Play : AudioCommand::Stop);
    }

    LevelScene::DoorPose LevelScene::GetDoorPose(std::size_t index, double progress) const
    {
        const auto& door = level_.doors[index];
        const float fraction = DoorFraction(progress);
        DoorPose pose{};
        for (std::size_t axis = 0; axis < pose.position.size(); ++axis)
            pose.position[axis] =
                std::lerp(door.closedPosition[axis], door.openPosition[axis], fraction);
        if (door.collider)
        {
            auto& bounds = pose.bounds.emplace(*door.collider);
            for (std::size_t axis = 0; axis < pose.position.size(); ++axis)
            {
                const float offset = pose.position[axis] - door.closedPosition[axis];
                bounds.minimum[axis] += offset;
                bounds.maximum[axis] += offset;
            }
        }
        return pose;
    }

    void LevelScene::ApplyDoorPose(std::size_t index, const DoorPose& pose)
    {
        const auto& door = level_.doors[index];
        if (pose.bounds)
            collision_.SetBounds(*doors_[index].collider, *pose.bounds);
        // Все примитивы двери используют одно смещение и сохраняют свои матрицы glTF.
        for (std::size_t instance = door.firstInstance;
             instance < door.firstInstance + door.instanceCount;
             ++instance)
            level_.instances[instance].transform.position = pose.position;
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
        const auto pose = GetDoorPose(index, progress);
        if (pose.bounds && playerCollider_)
        {
            const auto& collider = collision_.GetBounds(*state.collider);
            const auto& oldPosition = level_.instances[door.firstInstance].transform.position;
            std::array<float, 3> displacement;
            for (std::size_t axis = 0; axis < displacement.size(); ++axis)
                displacement[axis] = pose.position[axis] - oldPosition[axis];
            // Дверь ждёт, если её движение пересекло бы объём игрока.
            if (collision_.SweepBox(collider, displacement, CollisionLayer::Character) ||
                collision_.SweepBox(*pose.bounds, {}, CollisionLayer::Character))
            {
                SetDoorMotor(index, false);
                // Посылаем выход при начале блокировки, как StartBlocked у двери в Source.
                const bool wasBlockedClosing = std::exchange(state.blockedClosing, !state.opening);
                if (state.blockedClosing && !wasBlockedClosing)
                    EmitOutputs(EntityOutputs(level_, door.entityIndex, BlockedClosingOutput),
                                until);
                return;
            }
        }
        state.blockedClosing = false;
        state.progress = progress;
        ApplyDoorPose(index, pose);

        const bool arrived = progress == 0.0 || progress == 1.0;
        const auto emitter = level_.placements[door.entityIndex].audioEmitter;
        if (audio_ && emitter)
            audio_->SetEmitterPosition(*emitter, pose.position);
        SetDoorMotor(index, !arrived);
        if (arrived)
            EmitOutputs(EntityOutputs(level_,
                                      door.entityIndex,
                                      state.opening ? FullyOpenOutput : FullyClosedOutput),
                        until);
    }

    void LevelScene::Tick(const SceneTickInput& input)
    {
        if (pendingLevel_)
            return;
        const double elapsed = std::max(0.0f, input.deltaSeconds);
        const double until = simulationSeconds_ + elapsed;
        const auto initialPosition =
            player_ ? player_->GetFeetPosition() : camera_.GetFreePosition();
        camera_.Tick(input.camera, input.deltaSeconds, player_ ? &*player_ : nullptr, collision_);
        if (playerCollider_)
            collision_.SetBounds(*playerCollider_, player_->GetBounds());
        if (audio_)
            audio_->SetListener(GetAudioListener());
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
        // Нулевые задержки выходов движения исполняются в текущем тике.
        DispatchInputs(until);
        UpdateAnimationPoses(until);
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
