#pragma once
#include "Graphics/Scene.hpp"
#include <string>
#include <string_view>

namespace Eugenix
{
    inline constexpr char LevelInspectionVersion[] = "EugenixLevelInspection001";
    inline constexpr char LevelEditingVersion[] = "EugenixLevelEditing001";
    inline constexpr char LevelIoEditingVersion[] = "EugenixLevelEditing002";
    inline constexpr char LevelIoStructureEditingVersion[] = "EugenixLevelEditing003";
    inline constexpr char LevelEntityEditingVersion[] = "EugenixLevelEditing004";
    inline constexpr char LevelEntityRenamingVersion[] = "EugenixLevelEditing005";
    inline constexpr char LevelEntityDuplicationVersion[] = "EugenixLevelEditing006";
    inline constexpr char LevelEditHistoryVersion[] = "EugenixLevelEditing007";
    inline constexpr char LevelViewportVersion[] = "EugenixLevelViewport001";
    inline constexpr char LevelEntityClassesVersion[] = "EugenixLevelEntityClasses002";
    inline constexpr char LevelOutputEditingVersion[] = "EugenixLevelOutputEditing001";
    inline constexpr char ParameterizedIoVersion[] = "EugenixLevelParameterizedIo001";
    struct EntityClass;

    enum class InspectionEntityKind
    {
        Spawn,
        Trigger,
        Button,
        Relay,
        Door,
        Point
    };

    enum class LevelInput : std::uint8_t
    {
        Open,
        Close,
        Toggle,
        Trigger
    };

    inline const char* LevelInputName(LevelInput input)
    {
        constexpr std::array names{"open", "close", "toggle", "trigger"};
        return names[static_cast<std::size_t>(input)];
    }

    inline std::span<const LevelInput> LevelInputs(InspectionEntityKind kind)
    {
        static constexpr std::array door{LevelInput::Open, LevelInput::Close, LevelInput::Toggle};
        static constexpr std::array relay{LevelInput::Trigger};
        if (kind == InspectionEntityKind::Door)
            return door;
        if (kind == InspectionEntityKind::Relay)
            return relay;
        return {};
    }

    inline constexpr std::string_view EndTouchOutput = "OnEndTouch";
    inline constexpr std::string_view FullyOpenOutput = "OnFullyOpen";
    inline constexpr std::string_view FullyClosedOutput = "OnFullyClosed";
    inline constexpr std::string_view BlockedClosingOutput = "OnBlockedClosing";

    inline std::span<const std::string_view> LevelOutputEvents(InspectionEntityKind kind)
    {
        static constexpr std::array trigger{std::string_view{"onEnter"}, EndTouchOutput};
        static constexpr std::array button{std::string_view{"onUse"}};
        static constexpr std::array relay{std::string_view{"onTrigger"}};
        static constexpr std::array door{FullyOpenOutput, FullyClosedOutput, BlockedClosingOutput};
        switch (kind)
        {
        case InspectionEntityKind::Trigger:
            return trigger;
        case InspectionEntityKind::Button:
            return button;
        case InspectionEntityKind::Relay:
            return relay;
        case InspectionEntityKind::Door:
            return door;
        default:
            return {};
        }
    }

    struct InspectionEntity
    {
        std::string name;
        InspectionEntityKind kind;
        std::optional<Transform> transform;
    };

    struct LevelEntityCreation
    {
        InspectionEntityKind kind;
        std::string_view name;
        std::array<float, 3> position{};
        std::string_view modelPath;
    };

    struct InspectionConnection
    {
        std::size_t source;
        std::size_t target;
        std::string output;
        std::string input;
        float delaySeconds;
    };

    struct LevelInspection
    {
        std::vector<InspectionEntity> entities;
        std::vector<InspectionConnection> connections;
    };

    class ILevelInspection
    {
    public:
        virtual ~ILevelInspection() = default;
        // Снимок содержит собственные данные и остаётся доступным после перезагрузки.
        [[nodiscard]] virtual LevelInspection InspectLevel() const = 0;
    };

    class ILevelEditing : public ILevelInspection
    {
    public:
        // Для двери возвращается исходная закрытая поза.
        [[nodiscard]] virtual std::optional<Transform>
        GetEditableTransform(std::string_view name) const = 0;
        virtual void SetEntityTransform(std::string_view name, Transform transform) = 0;
        [[nodiscard]] virtual bool HasUnsavedChanges() const noexcept = 0;
        virtual void SaveLevel() = 0;
    };

    class ILevelIoEditing : public ILevelEditing
    {
    public:
        // Индекс соответствует связи из последнего снимка текущего уровня.
        virtual void SetConnection(std::size_t index,
                                   std::string_view target,
                                   std::string_view input,
                                   float delaySeconds) = 0;
    };

    class ILevelIoStructureEditing : public ILevelIoEditing
    {
    public:
        // Индексы источника и связи берутся из текущего снимка инспектора.
        virtual void AddConnection(std::size_t source,
                                   std::string_view target,
                                   std::string_view input,
                                   float delaySeconds) = 0;
        virtual void RemoveConnection(std::size_t index) = 0;
    };

    class ILevelEntityEditing : public ILevelIoStructureEditing
    {
    public:
        [[nodiscard]] virtual bool CanEditEntities() const noexcept = 0;
        [[nodiscard]] virtual bool NeedsEntityReload() const noexcept = 0;
        virtual void AddEntity(const LevelEntityCreation& creation) = 0;
        virtual void RemoveEntity(std::string_view name) = 0;
    };

    class ILevelOutputEditing
    {
    public:
        virtual ~ILevelOutputEditing() = default;
        virtual void AddOutputConnection(std::size_t source,
                                         std::string_view event,
                                         std::string_view target,
                                         std::string_view input,
                                         float delaySeconds) = 0;
    };

    class ILevelParameterizedIo
    {
    public:
        virtual ~ILevelParameterizedIo() = default;
        [[nodiscard]] virtual std::vector<std::string> GetConnectionParameters() const = 0;
        [[nodiscard]] virtual std::vector<std::string>
        GetAnimationClips(std::string_view target) const = 0;
        virtual void SetParameterizedConnection(std::size_t index,
                                                std::string_view target,
                                                std::string_view input,
                                                float delaySeconds,
                                                std::string_view parameter) = 0;
        virtual void AddParameterizedConnection(std::size_t source,
                                                std::string_view event,
                                                std::string_view target,
                                                std::string_view input,
                                                float delaySeconds,
                                                std::string_view parameter) = 0;
    };

    class ILevelEntityRenaming : public ILevelEntityEditing
    {
    public:
        virtual void RenameEntity(std::string_view name, std::string_view newName) = 0;
    };

    class ILevelEntityDuplication : public ILevelEntityRenaming
    {
    public:
        // Возвращает уникальное имя созданной копии.
        [[nodiscard]] virtual std::string DuplicateEntity(std::string_view name) = 0;
    };

    class ILevelEditHistory : public ILevelEntityDuplication
    {
    public:
        [[nodiscard]] virtual bool CanUndo() const noexcept = 0;
        [[nodiscard]] virtual bool CanRedo() const noexcept = 0;
        virtual void Undo() = 0;
        virtual void Redo() = 0;
        // Непрерывное перетаскивание поля записывается одним действием.
        virtual void SetEditGestureActive(bool active) noexcept = 0;
    };

    class ILevelViewport
    {
    public:
        virtual ~ILevelViewport() = default;
        // Координаты клика нормализованы относительно кадра, ось Y направлена вниз.
        [[nodiscard]] virtual std::optional<std::string>
        PickEntity(const SceneCamera& camera, std::array<float, 2> ndc) const = 0;
        [[nodiscard]] virtual std::optional<DebugBox>
        GetSelectionBounds(std::string_view name) const = 0;
    };

    class ILevelEntityClasses
    {
    public:
        virtual ~ILevelEntityClasses() = default;
        [[nodiscard]] virtual std::span<const EntityClass* const>
        GetEntityClasses() const noexcept = 0;
        [[nodiscard]] virtual const EntityClass*
        GetEntityClass(std::string_view name) const noexcept = 0;
        [[nodiscard]] virtual std::vector<std::string>
        GetEntityProperties(std::string_view name) const = 0;
        virtual void AddRegisteredEntity(std::string_view type,
                                         const LevelEntityCreation& placement,
                                         std::span<const std::string> properties) = 0;
        virtual void SetEntityProperties(std::string_view name,
                                         std::span<const std::string> properties) = 0;
    };
} // namespace Eugenix
