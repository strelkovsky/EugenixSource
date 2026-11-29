#include "ImGuiTools.hpp"
#include "Core/Log.hpp"
#include "Core/SystemRegistry.hpp"
#include "DebugConsole.hpp"
#include "LevelInspection.hpp"
#include "Platform/SDLPlatform.hpp"
#include "Scene/EntityClassRegistry.hpp"
#include <backends/imgui_impl_sdl3.h>
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace Eugenix
{
    namespace
    {
        const char* KindName(InspectionEntityKind kind)
        {
            switch (kind)
            {
            case InspectionEntityKind::Spawn:
                return "Spawn";
            case InspectionEntityKind::Trigger:
                return "Trigger";
            case InspectionEntityKind::Button:
                return "Button";
            case InspectionEntityKind::Relay:
                return "Relay";
            case InspectionEntityKind::Door:
                return "Door";
            case InspectionEntityKind::Point:
                return "Point";
            }
            return "";
        }

        int FilterConsoleText(ImGuiInputTextCallbackData* input)
        {
            const auto character = input->EventChar;
            // Клавиша открытия консоли и её текстовое событие приходят отдельно.
            return character < ' ' || character > '~' || character == '`' || character == '~';
        }

        void DrawClassFields(const EntityClass& definition, std::span<std::string> values)
        {
            for (std::size_t i = 0; i < definition.keys.size(); ++i)
            {
                const auto& key = definition.keys[i];
                const std::string label(key.name);
                if (key.type == EntityKeyType::Boolean)
                {
                    bool enabled = values[i] == "true";
                    if (ImGui::Checkbox(label.c_str(), &enabled))
                        values[i] = enabled ? "true" : "false";
                }
                else
                {
                    ImGui::SetNextItemWidth(250.0f);
                    ImGui::InputText(label.c_str(), &values[i]);
                }
            }
        }

    } // namespace

    ImGuiTools::ImGuiTools(const ILevelInspection* level,
                           ILevelEditing* editor,
                           ILevelIoStructureEditing* ioEditor,
                           ILevelEntityEditing* entityEditor,
                           ILevelEntityRenaming* entityRenamer,
                           ILevelEntityDuplication* entityDuplicator,
                           ILevelEditHistory* history) noexcept
        : level_(level ? level : entityEditor), editor_(editor ? editor : entityEditor),
          ioEditor_(ioEditor ? ioEditor : entityEditor), entityEditor_(entityEditor),
          entityRenamer_(entityRenamer), entityDuplicator_(entityDuplicator), history_(history)
    {
    }

    bool ImGuiTools::Initialize(SystemRegistry& systems)
    {
        auto* platform = dynamic_cast<SDLPlatform*>(systems.TryGet<IPlatform>());
        if (!platform || !platform->GetWindow())
            throw std::runtime_error("ImGui tools require an SDL window");
        IMGUI_CHECKVERSION();
        auto* context = ImGui::CreateContext();
        ImGui::SetCurrentContext(context);
        if (!ImGui_ImplSDL3_InitForVulkan(platform->GetWindow()))
        {
            ImGui::DestroyContext(context);
            throw std::runtime_error("Could not initialize ImGui for SDL");
        }
        context_ = context;
        platform_ = platform;
        console_ = systems.TryGet<DebugConsole>();
        platform_->SetEventSink([](void* data, const SDL_Event& event)
                                { static_cast<ImGuiTools*>(data)->ProcessEvent(event); },
                                this);
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.BackendRendererName = "Eugenix RHI";
        io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        // ImGui проверяет готовность атласа даже для пустого кадра.
        unsigned char* pixels = nullptr;
        int width = 0, height = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
        io.Fonts->SetTexID(ImTextureID{1});

        ImGui::StyleColorsDark();
        auto& style = ImGui::GetStyle();
        style.WindowRounding = 5.0f;
        style.FrameRounding = 3.0f;
        style.WindowPadding = {12.0f, 12.0f};
        style.ItemSpacing = {8.0f, 6.0f};
        style.Colors[ImGuiCol_WindowBg] = {0.022f, 0.029f, 0.041f, 0.99f};
        style.Colors[ImGuiCol_TitleBgActive] = {0.032f, 0.085f, 0.13f, 1.0f};
        style.Colors[ImGuiCol_Header] = {0.030f, 0.18f, 0.25f, 1.0f};
        style.Colors[ImGuiCol_HeaderHovered] = {0.040f, 0.24f, 0.34f, 1.0f};
        Log(LogLevel::Info, "Tools", "Press F2 for the level inspector.");
        return true;
    }

    void ImGuiTools::Shutdown() noexcept
    {
        if (context_)
        {
            platform_->SetEventSink(nullptr);
            ImGui::SetCurrentContext(context_);
            ImGui_ImplSDL3_Shutdown();
            ImGui::DestroyContext(context_);
        }
        context_ = nullptr;
        platform_ = nullptr;
        console_ = nullptr;
        inspectorOpen_ = focusConsole_ = consumeNextInput_ = false;
        selected_.clear();
        editorStatus_.clear();
        command_.fill(0);
    }

    void ImGuiTools::SetInspectorOpen(bool open) noexcept
    {
        inspectorOpen_ = open;
        consumeNextInput_ = true;
    }

    void ImGuiTools::SetLevelViewport(const ILevelViewport* viewport) noexcept
    {
        viewport_ = viewport;
    }

    void ImGuiTools::SetEntityClasses(ILevelEntityClasses* classes) noexcept
    {
        entityClasses_ = classes;
    }

    void ImGuiTools::SetOutputEditor(ILevelOutputEditing* editor) noexcept
    {
        outputEditor_ = editor;
    }

    void ImGuiTools::SetParameterizedIo(ILevelParameterizedIo* editor) noexcept
    {
        parameterizedIo_ = editor;
    }

    std::optional<DebugBox> ImGuiTools::GetSelectionBounds() const
    {
        return inspectorOpen_ && viewport_ && !selected_.empty()
                   ? viewport_->GetSelectionBounds(selected_)
                   : std::nullopt;
    }

    bool ImGuiTools::ConsumeInputBlock() noexcept
    {
        return std::exchange(consumeNextInput_, false) || inspectorOpen_ ||
               (console_ && console_->IsOpen());
    }

    void ImGuiTools::ProcessEvent(const SDL_Event& event)
    {
        ImGui::SetCurrentContext(context_);
        if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
            event.key.windowID == SDL_GetWindowID(platform_->GetWindow()))
        {
            const auto key = event.key.scancode;
            if (key == SDL_SCANCODE_F2)
            {
                SetInspectorOpen(!inspectorOpen_);
                return;
            }
            const bool consoleOpen = console_ && console_->IsOpen();
            if (console_ &&
                (key == SDL_SCANCODE_GRAVE || (key == SDL_SCANCODE_ESCAPE && consoleOpen)))
            {
                console_->SetOpen(!consoleOpen);
                focusConsole_ = !consoleOpen;
                consumeNextInput_ = true;
                return;
            }
            if (key == SDL_SCANCODE_ESCAPE && inspectorOpen_)
            {
                SetInspectorOpen(false);
                return;
            }
        }
        ImGui_ImplSDL3_ProcessEvent(&event);
    }

    ImDrawData* ImGuiTools::BuildFrame(const SceneCamera* camera)
    {
        ImGui::SetCurrentContext(context_);
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        editGestureSeen_ = false;
        if (inspectorOpen_)
            DrawInspector(camera);
        if (history_ && !editGestureSeen_)
            history_->SetEditGestureActive(false);
        if (console_ && console_->IsOpen())
            DrawConsole();
        ImGui::Render();
        return ImGui::GetDrawData();
    }

    void ImGuiTools::SelectFromViewport(const SceneCamera* camera)
    {
        const auto& io = ImGui::GetIO();
        if (!viewport_ || !camera || !ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
            io.WantCaptureMouse || ImGui::IsAnyItemActive() ||
            ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
            return;

        const auto origin = ImGui::GetMainViewport()->Pos;
        const auto mouse = io.MousePos;
        const auto window = ImGui::GetWindowPos();
        const auto size = ImGui::GetWindowSize();
        // В первом кадре открытое окно ещё может не учитываться в WantCaptureMouse.
        if (mouse.x >= window.x && mouse.x < window.x + size.x && mouse.y >= window.y &&
            mouse.y < window.y + size.y)
            return;
        const float x = mouse.x - origin.x;
        const float y = mouse.y - origin.y;
        if (x < 0.0f || y < 0.0f || x >= io.DisplaySize.x || y >= io.DisplaySize.y)
            return;
        const auto candidate = viewport_->PickEntity(
            *camera, {2.0f * x / io.DisplaySize.x - 1.0f, 2.0f * y / io.DisplaySize.y - 1.0f});
        if (candidate)
            selected_ = *candidate;
    }

    void ImGuiTools::DrawInspector(const SceneCamera* camera)
    {
        const auto display = ImGui::GetIO().DisplaySize;
        const float width = std::clamp(display.x - 28.0f, 160.0f, 650.0f);
        const float height = std::clamp(display.y - 28.0f, 100.0f, 420.0f);
        ImGui::SetNextWindowPos({std::max(14.0f, display.x - width - 14.0f), 14.0f},
                                ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize({width, height}, ImGuiCond_FirstUseEver);
        const bool visible = ImGui::Begin("Level Inspector", &inspectorOpen_);
        if (inspectorOpen_)
            SelectFromViewport(camera);
        if (visible)
        {
            const bool canEditEntities = entityEditor_ && entityEditor_->CanEditEntities();
            if (canEditEntities)
            {
                DrawSaveLevel();
                DrawAddEntity();
                if (entityEditor_->NeedsEntityReload())
                    ImGui::TextDisabled(editor_->HasUnsavedChanges()
                                            ? "Save and reload to apply entity changes"
                                            : "Reload to apply entity changes");
            }
            const auto level = level_ ? level_->InspectLevel() : LevelInspection{};
            if (!canEditEntities && editor_ && !level.entities.empty())
                DrawSaveLevel();
            if (level.entities.empty())
                ImGui::TextDisabled("No named entities in the current scene");
            else
            {
                auto selected =
                    std::ranges::find(level.entities, selected_, &InspectionEntity::name);
                if (selected == level.entities.end())
                {
                    selected = level.entities.begin();
                    selected_ = selected->name;
                }
                const float listWidth = std::min(182.0f, ImGui::GetContentRegionAvail().x * 0.34f);
                ImGui::BeginChild("entities", {listWidth, 0}, ImGuiChildFlags_Borders);
                ImGui::SeparatorText("Entities");
                for (auto entity = level.entities.begin(); entity != level.entities.end(); ++entity)
                {
                    ImGui::PushID(static_cast<int>(entity - level.entities.begin()));
                    if (ImGui::Selectable(entity->name.c_str(), entity == selected))
                    {
                        selected = entity;
                        selected_ = entity->name;
                    }
                    const auto* definition =
                        entityClasses_ ? entityClasses_->GetEntityClass(entity->name) : nullptr;
                    if (definition)
                        ImGui::TextDisabled("%.*s",
                                            static_cast<int>(definition->label.size()),
                                            definition->label.data());
                    else
                        ImGui::TextDisabled("%s", KindName(entity->kind));
                    ImGui::PopID();
                }
                ImGui::EndChild();
                ImGui::SameLine();
                ImGui::BeginChild("selection", {0, 0});
                ImGui::PushID(selected->name.c_str());
                ImGui::TextUnformatted(selected->name.c_str());
                const auto* definition =
                    entityClasses_ ? entityClasses_->GetEntityClass(selected->name) : nullptr;
                ImGui::TextDisabled("%s",
                                    definition ? std::string(definition->type).c_str()
                                               : KindName(selected->kind));
                if (canEditEntities)
                {
                    if (entityRenamer_)
                    {
                        DrawRenameEntity(*selected);
                        ImGui::SameLine();
                    }
                    if (entityDuplicator_)
                    {
                        DrawDuplicateEntity(*selected);
                        ImGui::SameLine();
                    }
                    DrawRemoveEntity(*selected);
                }
                if (definition)
                    DrawRegisteredProperties(*selected, *definition);
                DrawTransform(*selected);
                const auto index = static_cast<std::size_t>(selected - level.entities.begin());
                DrawLinks(level, index, true);
                DrawLinks(level, index, false);
                ImGui::PopID();
                ImGui::EndChild();
            }
        }
        ImGui::End();
    }

    void ImGuiTools::DrawAddEntity()
    {
        if (ImGui::Button("Add entity"))
        {
            newEntityKind_ = static_cast<std::size_t>(InspectionEntityKind::Relay);
            newEntityClass_ = nullptr;
            entityProperties_.clear();
            newEntityName_.fill(0);
            newEntityModel_.fill(0);
            newEntityPosition_ = {};
            entityDialogError_.clear();
            ImGui::OpenPopup("Add entity");
        }
        if (!ImGui::BeginPopupModal("Add entity", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;

        constexpr std::array kinds{InspectionEntityKind::Spawn,
                                   InspectionEntityKind::Trigger,
                                   InspectionEntityKind::Button,
                                   InspectionEntityKind::Relay,
                                   InspectionEntityKind::Door};
        const auto kind = kinds[newEntityKind_];
        ImGui::SetNextItemWidth(250.0f);
        const std::string classLabel =
            newEntityClass_ ? std::string(newEntityClass_->label) : KindName(kind);
        if (ImGui::BeginCombo("Type", classLabel.c_str()))
        {
            for (std::size_t i = 0; i < kinds.size(); ++i)
            {
                if (ImGui::Selectable(KindName(kinds[i]), !newEntityClass_ && kind == kinds[i]))
                {
                    newEntityClass_ = nullptr;
                    entityProperties_.clear();
                    newEntityKind_ = i;
                    newEntityPosition_[1] = kinds[i] == InspectionEntityKind::Spawn ? 1.58f : 0.0f;
                }
                if (!newEntityClass_ && kind == kinds[i])
                    ImGui::SetItemDefaultFocus();
            }
            if (entityClasses_)
                for (const auto* definition : entityClasses_->GetEntityClasses())
                {
                    const std::string label(definition->label);
                    if (ImGui::Selectable(label.c_str(), definition == newEntityClass_))
                    {
                        newEntityClass_ = definition;
                        newEntityKind_ = static_cast<std::size_t>(InspectionEntityKind::Trigger);
                        newEntityPosition_[1] = 0.0f;
                        entityProperties_.clear();
                        for (const auto& key : definition->keys)
                            entityProperties_.emplace_back(key.defaultValue);
                    }
                    if (definition == newEntityClass_)
                        ImGui::SetItemDefaultFocus();
                }
            ImGui::EndCombo();
        }
        const auto placementKind = newEntityClass_ && newEntityClass_->host == EntityHost::Point
                                       ? InspectionEntityKind::Point
                                       : kinds[newEntityKind_];
        ImGui::SetNextItemWidth(250.0f);
        ImGui::InputText("Name", newEntityName_.data(), newEntityName_.size());
        if (placementKind != InspectionEntityKind::Relay)
        {
            ImGui::SetNextItemWidth(250.0f);
            ImGui::InputFloat3("Position", newEntityPosition_.data(), "%.3f");
        }
        if (placementKind == InspectionEntityKind::Door ||
            placementKind == InspectionEntityKind::Trigger ||
            placementKind == InspectionEntityKind::Button ||
            placementKind == InspectionEntityKind::Point)
        {
            ImGui::SetNextItemWidth(250.0f);
            const auto* hint =
                placementKind == InspectionEntityKind::Door ? "Required" : "Optional";
            ImGui::InputTextWithHint(
                "glTF model path", hint, newEntityModel_.data(), newEntityModel_.size());
        }
        if (newEntityClass_)
            DrawClassFields(*newEntityClass_, entityProperties_);

        if (ImGui::Button("Create"))
        {
            try
            {
                const LevelEntityCreation placement{placementKind,
                                                    newEntityName_.data(),
                                                    newEntityPosition_,
                                                    newEntityModel_.data()};
                if (newEntityClass_)
                    entityClasses_->AddRegisteredEntity(
                        newEntityClass_->type, placement, entityProperties_);
                else
                    entityEditor_->AddEntity(placement);
                selected_ = newEntityName_.data();
                editorStatus_.clear();
                ImGui::CloseCurrentPopup();
            }
            catch (const std::exception& error)
            {
                entityDialogError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        if (!entityDialogError_.empty())
            ImGui::TextWrapped("%s", entityDialogError_.c_str());
        ImGui::EndPopup();
    }

    void ImGuiTools::DrawRegisteredProperties(const InspectionEntity& entity,
                                              const EntityClass& definition)
    {
        if (definition.keys.empty())
            return;
        if (ImGui::SmallButton("Edit properties"))
        {
            entityProperties_ = entityClasses_->GetEntityProperties(entity.name);
            entityDialogError_.clear();
            ImGui::OpenPopup("Entity properties");
        }
        if (!ImGui::BeginPopupModal(
                "Entity properties", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;
        DrawClassFields(definition, entityProperties_);
        if (ImGui::Button("Apply"))
        {
            try
            {
                entityClasses_->SetEntityProperties(entity.name, entityProperties_);
                ImGui::CloseCurrentPopup();
            }
            catch (const std::exception& error)
            {
                entityDialogError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        if (!entityDialogError_.empty())
            ImGui::TextWrapped("%s", entityDialogError_.c_str());
        ImGui::EndPopup();
    }

    std::vector<std::string_view> ImGuiTools::InputNames(const InspectionEntity& entity) const
    {
        std::vector<std::string_view> names;
        if (const auto* definition =
                entityClasses_ ? entityClasses_->GetEntityClass(entity.name) : nullptr)
        {
            for (const auto& input : definition->inputs)
                names.push_back(input.name);
        }
        else
        {
            for (const auto input : LevelInputs(entity.kind))
                names.emplace_back(LevelInputName(input));
        }
        return names;
    }

    void ImGuiTools::DrawRenameEntity(const InspectionEntity& entity)
    {
        if (ImGui::SmallButton("Rename"))
        {
            newEntityName_.fill(0);
            if (entity.name.size() < newEntityName_.size())
                std::ranges::copy(entity.name, newEntityName_.begin());
            entityDialogError_.clear();
            ImGui::OpenPopup("Rename entity");
        }
        if (!ImGui::BeginPopupModal("Rename entity", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;

        if (ImGui::IsWindowAppearing())
            ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(250.0f);
        const bool submit = ImGui::InputText("Name",
                                             newEntityName_.data(),
                                             newEntityName_.size(),
                                             ImGuiInputTextFlags_AutoSelectAll |
                                                 ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::Button("Rename") || submit)
        {
            try
            {
                entityRenamer_->RenameEntity(entity.name, newEntityName_.data());
                selected_ = newEntityName_.data();
                editorStatus_.clear();
                ImGui::CloseCurrentPopup();
            }
            catch (const std::exception& error)
            {
                entityDialogError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        if (!entityDialogError_.empty())
            ImGui::TextWrapped("%s", entityDialogError_.c_str());
        ImGui::EndPopup();
    }

    void ImGuiTools::DrawDuplicateEntity(const InspectionEntity& entity)
    {
        if (!ImGui::SmallButton("Duplicate"))
            return;
        try
        {
            selected_ = entityDuplicator_->DuplicateEntity(entity.name);
            editorStatus_.clear();
        }
        catch (const std::exception& error)
        {
            editorStatus_ = error.what();
            Log(LogLevel::Error, "Editor", editorStatus_);
        }
    }

    void ImGuiTools::DrawRemoveEntity(const InspectionEntity& entity)
    {
        if (ImGui::SmallButton("Remove entity"))
        {
            entityDialogError_.clear();
            ImGui::OpenPopup("Remove entity");
        }
        if (!ImGui::BeginPopupModal("Remove entity", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
            return;
        ImGui::Text("Remove %s and its I/O links?", entity.name.c_str());
        if (ImGui::Button("Remove"))
        {
            try
            {
                entityEditor_->RemoveEntity(entity.name);
                selected_.clear();
                editorStatus_.clear();
                ImGui::CloseCurrentPopup();
            }
            catch (const std::exception& error)
            {
                entityDialogError_ = error.what();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
            ImGui::CloseCurrentPopup();
        if (!entityDialogError_.empty())
            ImGui::TextWrapped("%s", entityDialogError_.c_str());
        ImGui::EndPopup();
    }

    void ImGuiTools::DrawLinks(const LevelInspection& level, std::size_t entity, bool outgoing)
    {
        const auto& source = level.entities[entity];
        const auto* definition =
            entityClasses_ ? entityClasses_->GetEntityClass(source.name) : nullptr;
        const std::array<std::string_view, 1> registeredEvent{
            definition && definition->output ? definition->output : ""};
        auto events = LevelOutputEvents(source.kind);
        if (definition)
            events = definition->output ? std::span<const std::string_view>{registeredEvent}
                                        : std::span<const std::string_view>{};
        const bool editable = outgoing && ioEditor_ && !events.empty();
        ImGui::SeparatorText(outgoing ? "Outputs" : "Inputs");
        if (!ImGui::BeginTable(outgoing ? "outputs" : "inputs",
                               editable ? 5 : 4,
                               ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
            return;
        ImGui::TableSetupColumn("Event");
        ImGui::TableSetupColumn(outgoing ? "Target" : "Source");
        ImGui::TableSetupColumn("Command");
        ImGui::TableSetupColumn("Delay");
        if (editable)
            ImGui::TableSetupColumn("##edit", ImGuiTableColumnFlags_WidthFixed, 42.0f);
        ImGui::TableHeadersRow();
        const auto parameters = parameterizedIo_ ? parameterizedIo_->GetConnectionParameters()
                                                 : std::vector<std::string>{};
        bool any = false;
        for (std::size_t i = 0; i < level.connections.size(); ++i)
        {
            const auto& edge = level.connections[i];
            if ((outgoing ? edge.source : edge.target) != entity)
                continue;
            const auto& name = level.entities[outgoing ? edge.target : edge.source].name;
            any = true;
            ImGui::PushID(static_cast<int>(i));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(edge.output.c_str());
            ImGui::TableNextColumn();
            if (ImGui::SmallButton(name.c_str()))
                selected_ = name;
            ImGui::TableNextColumn();
            const auto parameter =
                i < parameters.size() ? std::string_view{parameters[i]} : std::string_view{};
            if (parameter.empty())
                ImGui::TextUnformatted(edge.input.c_str());
            else
                ImGui::Text("%s (%s)", edge.input.c_str(), parameters[i].c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%.3g s", edge.delaySeconds);
            if (editable)
            {
                ImGui::TableNextColumn();
                if (ImGui::SmallButton("Edit"))
                    ImGui::OpenPopup("io-link");
                DrawLinkEditor(level, entity, i, {}, parameter);
            }
            ImGui::PopID();
        }
        ImGui::EndTable();
        if (!any)
            ImGui::TextDisabled("None");
        if (editable)
        {
            auto target = std::ranges::find_if(level.entities,
                                               [&](const auto& candidate)
                                               {
                                                   return &candidate != &level.entities[entity] &&
                                                          !InputNames(candidate).empty();
                                               });
            if (target == level.entities.end() && !InputNames(source).empty())
                target = level.entities.begin() + static_cast<std::ptrdiff_t>(entity);
            ImGui::BeginDisabled(target == level.entities.end());
            if (ImGui::SmallButton("Add output"))
            {
                newLink_ = {static_cast<std::size_t>(target - level.entities.begin()),
                            InputNames(*target).front(),
                            0.0f,
                            events.front()};
                ImGui::OpenPopup("add-io-link");
            }
            ImGui::EndDisabled();
            DrawLinkEditor(level, entity, std::nullopt, events);
        }
    }

    void ImGuiTools::DrawLinkEditor(const LevelInspection& level,
                                    std::size_t source,
                                    std::optional<std::size_t> index,
                                    std::span<const std::string_view> events,
                                    std::string_view parameter)
    {
        if (!ImGui::BeginPopup(index ? "io-link" : "add-io-link"))
            return;

        auto draft = newLink_;
        if (index)
        {
            const auto& edge = level.connections[*index];
            draft = {
                edge.target, edge.input, edge.delaySeconds, edge.output, std::string(parameter)};
        }
        auto& [target, input, delay, event, argument] = draft;
        if (target >= level.entities.size() || InputNames(level.entities[target]).empty())
        {
            ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
            return;
        }
        bool changed = false;

        if (outputEditor_ && events.size() > 1 && ImGui::BeginCombo("Event", event.data()))
        {
            for (const auto name : events)
                if (ImGui::Selectable(name.data(), event == name))
                    event = name;
            ImGui::EndCombo();
        }

        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::BeginCombo("Target", level.entities[target].name.c_str()))
        {
            for (std::size_t i = 0; i < level.entities.size(); ++i)
            {
                const auto& entity = level.entities[i];
                const auto inputs = InputNames(entity);
                if (inputs.empty())
                    continue;
                ImGui::PushID(static_cast<int>(i));
                if (ImGui::Selectable(entity.name.c_str(), i == target) && i != target)
                {
                    target = i;
                    if (std::ranges::find(inputs, input) == inputs.end())
                        input = inputs.front();
                    changed = true;
                }
                if (i == target)
                    ImGui::SetItemDefaultFocus();
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }

        ImGui::SetNextItemWidth(200.0f);
        const std::string command(input);
        if (ImGui::BeginCombo("Command", command.c_str()))
        {
            for (const auto option : InputNames(level.entities[target]))
            {
                const std::string name(option);
                if (ImGui::Selectable(name.c_str(), input == option) && input != option)
                {
                    input = option;
                    changed = true;
                }
                if (input == option)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }

        if (parameterizedIo_ && input == "SetAnimation")
        {
            const auto clips = parameterizedIo_->GetAnimationClips(level.entities[target].name);
            if (!clips.empty() && std::ranges::find(clips, argument) == clips.end())
            {
                argument = clips.front();
                changed = true;
            }
            ImGui::SetNextItemWidth(200.0f);
            if (ImGui::BeginCombo("Clip", argument.c_str()))
            {
                for (const auto& name : clips)
                    if (ImGui::Selectable(name.c_str(), argument == name))
                    {
                        argument = name;
                        changed = true;
                    }
                ImGui::EndCombo();
            }
        }
        else if (changed)
            argument.clear();

        ImGui::SetNextItemWidth(200.0f);
        if (ImGui::DragFloat("Delay (s)",
                             &delay,
                             0.05f,
                             0.0f,
                             std::numeric_limits<float>::max(),
                             "%.3f",
                             ImGuiSliderFlags_AlwaysClamp))
            changed = true;
        if (index)
            TrackEditGesture();
        bool add = false;
        bool remove = false;
        if (index)
        {
            if (ImGui::Button("Done"))
                ImGui::CloseCurrentPopup();
            ImGui::SameLine();
            remove = ImGui::Button("Remove");
        }
        else
        {
            add = ImGui::Button("Add");
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
                ImGui::CloseCurrentPopup();
            newLink_ = draft;
        }
        try
        {
            if (add && parameterizedIo_)
                parameterizedIo_->AddParameterizedConnection(
                    source, event, level.entities[target].name, input, delay, argument);
            else if (add && outputEditor_)
                outputEditor_->AddOutputConnection(
                    source, event, level.entities[target].name, input, delay);
            else if (add)
                ioEditor_->AddConnection(source, level.entities[target].name, input, delay);
            else if (remove)
                ioEditor_->RemoveConnection(*index);
            else if (index && changed && parameterizedIo_)
                parameterizedIo_->SetParameterizedConnection(
                    *index, level.entities[target].name, input, delay, argument);
            else if (index && changed)
                ioEditor_->SetConnection(*index, level.entities[target].name, input, delay);
            if (add || remove || (index && changed))
                editorStatus_.clear();
            if (add || remove)
                ImGui::CloseCurrentPopup();
        }
        catch (const std::exception& error)
        {
            editorStatus_ = error.what();
            Log(LogLevel::Error, "Editor", editorStatus_);
        }
        ImGui::EndPopup();
    }

    void ImGuiTools::DrawSaveLevel()
    {
        const bool dirty = editor_->HasUnsavedChanges();
        ImGui::BeginDisabled(!dirty);
        const bool save = ImGui::Button("Save level");
        ImGui::EndDisabled();
        if (save)
        {
            try
            {
                editor_->SaveLevel();
                editorStatus_ = "Level saved";
                Log(LogLevel::Info, "Editor", editorStatus_);
            }
            catch (const std::exception& error)
            {
                editorStatus_ = error.what();
                Log(LogLevel::Error, "Editor", editorStatus_);
            }
        }
        if (history_)
            DrawHistoryControls();
        if (editor_->HasUnsavedChanges())
        {
            ImGui::SameLine();
            ImGui::TextDisabled("Unsaved changes");
        }
        if (!editorStatus_.empty())
            ImGui::TextWrapped("%s", editorStatus_.c_str());
    }

    void ImGuiTools::DrawHistoryControls()
    {
        const bool canUndo = history_->CanUndo();
        const bool canRedo = history_->CanRedo();
        ImGui::SameLine();
        ImGui::BeginDisabled(!canUndo);
        const bool undo = ImGui::Button("Undo");
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(!canRedo);
        const bool redo = ImGui::Button("Redo");
        ImGui::EndDisabled();

        // Поля ввода сохраняют собственную историю текста и сочетания клавиш.
        const bool shortcuts =
            !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen(nullptr,
                                ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        const bool undoKey = shortcuts && ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z);
        const bool redoKey =
            shortcuts && (ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y) ||
                          ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z));
        const bool undoRequested = canUndo && (undo || undoKey);
        const bool redoRequested = canRedo && (redo || redoKey);
        if (!undoRequested && !redoRequested)
            return;
        try
        {
            if (undoRequested)
                history_->Undo();
            else
                history_->Redo();
            editorStatus_.clear();
        }
        catch (const std::exception& error)
        {
            editorStatus_ = error.what();
            Log(LogLevel::Error, "Editor", editorStatus_);
        }
    }

    void ImGuiTools::TrackEditGesture() noexcept
    {
        if (history_ && ImGui::IsItemActive())
        {
            if (ImGui::IsItemActivated())
                history_->SetEditGestureActive(false);
            editGestureSeen_ = true;
            history_->SetEditGestureActive(true);
        }
    }

    void ImGuiTools::DrawTransform(const InspectionEntity& entity)
    {
        const bool door = entity.kind == InspectionEntityKind::Door;
        ImGui::SeparatorText(door ? "Closed transform" : "Transform");
        if (!entity.transform)
        {
            ImGui::TextDisabled("No world transform");
            return;
        }
        constexpr float degrees = 180.0f / std::numbers::pi_v<float>;
        const auto base = editor_ ? editor_->GetEditableTransform(entity.name) : std::nullopt;
        if (base)
        {
            auto transform = *base;
            std::array<float, 2> rotation{transform.yaw * degrees, transform.pitch * degrees};
            ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * 0.60f);
            bool changed = ImGui::DragFloat3("Position", transform.position.data(), 0.01f);
            TrackEditGesture();
            if (ImGui::DragFloat2("Yaw / pitch (deg)", rotation.data(), 0.5f))
            {
                transform.yaw = rotation[0] / degrees;
                transform.pitch = rotation[1] / degrees;
                changed = true;
            }
            TrackEditGesture();
            if (entity.kind != InspectionEntityKind::Spawn)
            {
                changed |= ImGui::DragFloat3("Scale", transform.scale.data(), 0.01f);
                TrackEditGesture();
            }
            ImGui::PopItemWidth();
            if (changed)
            {
                try
                {
                    editor_->SetEntityTransform(entity.name, transform);
                    editorStatus_.clear();
                }
                catch (const std::exception& error)
                {
                    editorStatus_ = error.what();
                }
            }
            if (door)
            {
                const auto [x, y, z] = entity.transform->position;
                ImGui::TextDisabled("Current position  %.3f  %.3f  %.3f", x, y, z);
            }
            return;
        }
        const auto [x, y, z] = entity.transform->position;
        const auto [sx, sy, sz] = entity.transform->scale;
        ImGui::Text("Position   X %.3f   Y %.3f   Z %.3f", x, y, z);
        ImGui::Text("Rotation   yaw %.1f deg   pitch %.1f deg",
                    entity.transform->yaw * degrees,
                    entity.transform->pitch * degrees);
        ImGui::Text("Scale      X %.3f   Y %.3f   Z %.3f", sx, sy, sz);
    }

    void ImGuiTools::DrawConsole()
    {
        const auto display = ImGui::GetIO().DisplaySize;
        const float width = std::clamp(display.x - 28.0f, 160.0f, 610.0f);
        const float height = std::clamp(display.y - 28.0f, 100.0f, 285.0f);
        ImGui::SetNextWindowPos({14.0f, std::max(14.0f, display.y - height - 14.0f)},
                                ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize({width, height}, ImGuiCond_FirstUseEver);
        if (focusConsole_)
            ImGui::SetNextWindowFocus();
        bool open = true;
        if (ImGui::Begin("Console", &open))
        {
            if (ImGui::BeginChild("log", {0, -ImGui::GetFrameHeightWithSpacing()}))
            {
                const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
                for (const auto& entry : GetRecentLog())
                {
                    const auto color = entry.level == LogLevel::Error ? ImVec4{1, 0.45f, 0.35f, 1}
                                       : entry.level == LogLevel::Warning
                                           ? ImVec4{1, 0.75f, 0.3f, 1}
                                           : ImVec4{0.84f, 0.9f, 0.96f, 1};
                    ImGui::PushStyleColor(ImGuiCol_Text, color);
                    ImGui::TextWrapped("%s", entry.text.c_str());
                    ImGui::PopStyleColor();
                }
                if (atBottom)
                    ImGui::SetScrollHereY(1.0f);
            }
            ImGui::EndChild();
            ImGui::SetNextItemWidth(-1.0f);
            if (std::exchange(focusConsole_, false))
                ImGui::SetKeyboardFocusHere();
            if (ImGui::InputTextWithHint("##command",
                                         "Command",
                                         command_.data(),
                                         command_.size(),
                                         ImGuiInputTextFlags_EnterReturnsTrue |
                                             ImGuiInputTextFlags_CallbackCharFilter,
                                         FilterConsoleText))
            {
                console_->Execute(command_.data());
                command_.fill(0);
                focusConsole_ = true;
            }
        }
        ImGui::End();
        console_->SetOpen(open);
    }
} // namespace Eugenix
