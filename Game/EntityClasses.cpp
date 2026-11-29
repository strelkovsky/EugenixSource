#include "EntityClasses.hpp"
#include "Scene/EntityClassRegistry.hpp"
#include <array>
#include <charconv>
#include <cmath>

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

        float SoundNumber(std::string_view value, std::string_view name)
        {
            float number = 0.0f;
            const auto* end = value.data() + value.size();
            const auto result = std::from_chars(value.data(), end, number);
            if (result.ec != std::errc{} || result.ptr != end || !std::isfinite(number))
                throw std::runtime_error("Invalid sound property: " + std::string(name));
            return number;
        }

        EntitySound ReadAmbientSound(std::span<const std::string> values)
        {
            const float radius = SoundNumber(values[1], "radius");
            const float volume = SoundNumber(values[2], "volume");
            if (radius <= 0.0f || volume < 0.0f || volume > 1.0f)
                throw std::runtime_error(
                    "Sound radius must be positive and volume between 0 and 1");
            return {values[0], radius, volume, values[3] == "true", values[4] == "true"};
        }

        template <AudioCommand command> EntityInputResult ControlSound(std::span<const std::string>)
        {
            return {.audioCommand = command};
        }

        constexpr std::array ambientKeys{
            EntityKey{"message", true},
            EntityKey{"radius", false, EntityKeyType::Number, "8"},
            EntityKey{"volume", false, EntityKeyType::Number, "1"},
            EntityKey{"loop", false, EntityKeyType::Boolean, "true"},
            EntityKey{"startSilent", false, EntityKeyType::Boolean, "false"}};
        constexpr std::array ambientInputs{
            EntityInputDefinition{"PlaySound", ControlSound<AudioCommand::Play>},
            EntityInputDefinition{"StopSound", ControlSound<AudioCommand::Stop>},
            EntityInputDefinition{"ToggleSound", ControlSound<AudioCommand::Toggle>}};
        constexpr EntityClass ambient{"ambient_generic",
                                      "Ambient sound",
                                      ambientKeys,
                                      ambientInputs,
                                      {},
                                      nullptr,
                                      EntityHost::Point,
                                      ReadAmbientSound};
    } // namespace

    void RegisterGameEntityClasses(EntityClassRegistry& registry)
    {
        registry.Register(changeLevel);
        registry.Register(ambient);
    }
} // namespace Eugenix
