#pragma once
#include "Audio/IAudioSystem.hpp"
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace Eugenix
{
    inline constexpr std::array BuiltInEntityTypes{"spawn", "trigger", "button", "relay", "door"};

    enum class EntityHost
    {
        Trigger,
        Point
    };

    enum class EntityKeyType
    {
        Text,
        Number,
        Boolean
    };

    enum class AnimationCommand
    {
        Play,
        Stop,
        Select,
        Toggle
    };

    struct EntityAnimation
    {
        std::string_view clip;
        bool loop;
        std::optional<float> markerSeconds;
        std::string_view alternateClip;
        std::optional<float> alternateMarkerSeconds;
    };

    struct EntityKey
    {
        std::string_view name;
        bool required = false;
        EntityKeyType type = EntityKeyType::Text;
        std::string_view defaultValue;
    };

    struct EntityInputResult
    {
        bool fireOutput = false;
        // Строка должна ссылаться на свойство сущности или статические данные.
        std::string_view nextLevel;
        std::optional<AudioCommand> audioCommand;
        std::optional<AnimationCommand> animationCommand;
    };

    struct EntityInputDefinition
    {
        std::string_view name;
        EntityInputResult (*invoke)(std::span<const std::string> values);
        bool requiresParameter = false;
    };

    struct EntitySound
    {
        std::string file;
        float radius;
        float volume;
        bool loop;
        bool startSilent;
    };

    struct EntityClass
    {
        std::string_view type;
        std::string_view label;
        std::span<const EntityKey> keys;
        std::span<const EntityInputDefinition> inputs;
        std::string_view touchInput;
        const char* output;
        EntityHost host = EntityHost::Trigger;
        EntitySound (*sound)(std::span<const std::string> values) = nullptr;
        EntityAnimation (*animation)(std::span<const std::string> values) = nullptr;
    };

    class EntityClassRegistry final
    {
    public:
        // Модуль хранит статические описания до выгрузки DLL.
        void Register(const EntityClass& definition)
        {
            if (definition.type.empty() || Find(definition.type) ||
                std::ranges::find(BuiltInEntityTypes, definition.type) != BuiltInEntityTypes.end())
                throw std::logic_error("Duplicate or empty entity class name");
            constexpr std::array reserved{
                "type", "name", "position", "halfExtent", "model", "transform"};
            for (std::size_t i = 0; i < definition.keys.size(); ++i)
            {
                const auto name = definition.keys[i].name;
                if (name.empty() || (definition.output && name == definition.output) ||
                    std::ranges::find(reserved, name) != reserved.end() ||
                    std::ranges::find(definition.keys.first(i), name, &EntityKey::name) !=
                        definition.keys.first(i).end())
                    throw std::logic_error("Duplicate, empty or reserved entity property");
            }
            if (definition.output &&
                (*definition.output == '\0' ||
                 std::ranges::find(reserved, std::string_view(definition.output)) !=
                     reserved.end()))
                throw std::logic_error("Empty or reserved entity output");
            for (std::size_t i = 0; i < definition.inputs.size(); ++i)
            {
                const auto& input = definition.inputs[i];
                const auto previous = definition.inputs.first(i);
                if (input.name.empty() || !input.invoke ||
                    std::ranges::find(previous, input.name, &EntityInputDefinition::name) !=
                        previous.end())
                    throw std::logic_error("Invalid or duplicate entity input");
            }
            if (!definition.touchInput.empty() &&
                (definition.host != EntityHost::Trigger ||
                 !std::ranges::any_of(definition.inputs,
                                      [&](const auto& input)
                                      { return input.name == definition.touchInput; })))
                throw std::logic_error("Unknown touch input");
            classes_.push_back(&definition);
        }
        void Register(EntityClass&&) = delete;

        [[nodiscard]] const EntityClass* Find(std::string_view type) const noexcept
        {
            const auto found = std::ranges::find_if(
                classes_, [type](const auto* definition) { return definition->type == type; });
            return found == classes_.end() ? nullptr : *found;
        }

        [[nodiscard]] std::span<const EntityClass* const> Classes() const noexcept
        {
            return classes_;
        }

    private:
        std::vector<const EntityClass*> classes_;
    };
} // namespace Eugenix
