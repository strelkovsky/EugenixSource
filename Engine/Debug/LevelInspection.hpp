#pragma once
#include "Graphics/Scene.hpp"
#include <string>

namespace Eugenix
{
    inline constexpr char LevelInspectionVersion[] = "EugenixLevelInspection001";

    enum class InspectionEntityKind
    {
        Spawn,
        Trigger,
        Button,
        Relay,
        Door
    };

    struct InspectionEntity
    {
        std::string name;
        InspectionEntityKind kind;
        std::optional<Transform> transform;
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
} // namespace Eugenix
