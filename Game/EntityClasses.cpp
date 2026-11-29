#include "EntityClasses.hpp"
#include "Scene/EntityClassRegistry.hpp"
#include <array>

namespace Eugenix
{
    namespace
    {
        EntityInputResult ChangeLevel(std::span<const std::string> values)
        {
            return {.fireOutput = true, .nextLevel = values[0]};
        }

        constexpr std::array changeLevelKeys{EntityKey{"map", true}};
        constexpr std::array changeLevelInputs{EntityInputDefinition{"ChangeLevel", ChangeLevel}};
        constexpr EntityClass changeLevel{"trigger_changelevel",
                                          "Change level",
                                          changeLevelKeys,
                                          changeLevelInputs,
                                          "ChangeLevel",
                                          "OnChangeLevel"};
    } // namespace

    void RegisterGameEntityClasses(EntityClassRegistry& registry)
    {
        registry.Register(changeLevel);
    }
} // namespace Eugenix
