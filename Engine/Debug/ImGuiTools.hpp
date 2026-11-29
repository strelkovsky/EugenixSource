#pragma once
#include "Core/ISystem.hpp"
#include "Graphics/Scene.hpp"
#include <array>
#include <optional>
#include <string>
#include <string_view>

union SDL_Event;
struct ImDrawData;
struct ImGuiContext;

namespace Eugenix
{
    class DebugConsole;
    class ILevelInspection;
    class ILevelEditing;
    class ILevelIoStructureEditing;
    class ILevelEntityEditing;
    class ILevelEntityRenaming;
    class ILevelEntityDuplication;
    class ILevelEditHistory;
    class ILevelViewport;
    class ILevelEntityClasses;
    class ILevelOutputEditing;
    class ILevelParameterizedIo;
    struct EntityClass;
    class SDLPlatform;
    struct InspectionEntity;
    struct LevelInspection;

    class ImGuiTools final : public ISystem
    {
    public:
        explicit ImGuiTools(const ILevelInspection* level = nullptr,
                            ILevelEditing* editor = nullptr,
                            ILevelIoStructureEditing* ioEditor = nullptr,
                            ILevelEntityEditing* entityEditor = nullptr,
                            ILevelEntityRenaming* entityRenamer = nullptr,
                            ILevelEntityDuplication* entityDuplicator = nullptr,
                            ILevelEditHistory* history = nullptr) noexcept;
        bool Initialize(SystemRegistry& systems) override;
        void Shutdown() noexcept override;

        [[nodiscard]] bool ConsumeInputBlock() noexcept;
        [[nodiscard]] ImDrawData* BuildFrame(const SceneCamera* camera = nullptr);
        [[nodiscard]] std::optional<DebugBox> GetSelectionBounds() const;
        void SetInspectorOpen(bool open) noexcept;
        void SetLevelViewport(const ILevelViewport* viewport) noexcept;
        void SetEntityClasses(ILevelEntityClasses* classes) noexcept;
        void SetOutputEditor(ILevelOutputEditing* editor) noexcept;
        void SetParameterizedIo(ILevelParameterizedIo* editor) noexcept;

    private:
        struct LinkDraft
        {
            std::size_t target = 0;
            std::string_view input;
            float delay = 0.0f;
            std::string_view event;
            std::string parameter;
        };

        void ProcessEvent(const SDL_Event& event);
        void DrawInspector(const SceneCamera* camera);
        void SelectFromViewport(const SceneCamera* camera);
        void DrawAddEntity();
        void DrawRegisteredProperties(const InspectionEntity& entity,
                                      const EntityClass& definition);
        [[nodiscard]] std::vector<std::string_view>
        InputNames(const InspectionEntity& entity) const;
        void DrawRenameEntity(const InspectionEntity& entity);
        void DrawDuplicateEntity(const InspectionEntity& entity);
        void DrawRemoveEntity(const InspectionEntity& entity);
        void DrawTransform(const InspectionEntity& entity);
        void DrawLinks(const LevelInspection& level, std::size_t entity, bool outgoing);
        void DrawLinkEditor(const LevelInspection& level,
                            std::size_t source,
                            std::optional<std::size_t> index,
                            std::span<const std::string_view> events = {},
                            std::string_view parameter = {});
        void DrawSaveLevel();
        void DrawHistoryControls();
        void TrackEditGesture() noexcept;
        void DrawConsole();

        const ILevelInspection* level_;
        ILevelEditing* editor_;
        ILevelIoStructureEditing* ioEditor_;
        ILevelEntityEditing* entityEditor_;
        ILevelEntityRenaming* entityRenamer_;
        ILevelEntityDuplication* entityDuplicator_;
        ILevelEditHistory* history_;
        const ILevelViewport* viewport_ = nullptr;
        ILevelEntityClasses* entityClasses_ = nullptr;
        ILevelOutputEditing* outputEditor_ = nullptr;
        ILevelParameterizedIo* parameterizedIo_ = nullptr;
        SDLPlatform* platform_ = nullptr;
        DebugConsole* console_ = nullptr;
        ImGuiContext* context_ = nullptr;
        bool inspectorOpen_ = false;
        bool focusConsole_ = false;
        bool consumeNextInput_ = false;
        bool editGestureSeen_ = false;
        std::string selected_;
        std::string editorStatus_;
        LinkDraft newLink_;
        std::size_t newEntityKind_ = 0;
        const EntityClass* newEntityClass_ = nullptr;
        std::vector<std::string> entityProperties_;
        std::array<char, 129> newEntityName_{};
        std::array<char, 1024> newEntityModel_{};
        std::array<float, 3> newEntityPosition_{};
        std::string entityDialogError_;
        std::array<char, 129> command_{};
    };
} // namespace Eugenix
