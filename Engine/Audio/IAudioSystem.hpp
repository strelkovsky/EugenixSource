#pragma once
#include "Core/ISystem.hpp"
#include <array>
#include <filesystem>
#include <memory>
#include <vector>

namespace Eugenix
{
    inline constexpr int AudioSampleRate = 48000;
    using AudioPosition = std::array<float, 3>;

    enum class AudioCommand
    {
        Play,
        Stop,
        Toggle
    };

    struct AudioClip
    {
        // Источники хранятся как моно PCM, панорама создаётся при смешивании.
        std::vector<float> samples;
    };

    struct AudioListener
    {
        AudioPosition position{};
        AudioPosition right{1.0f, 0.0f, 0.0f};
    };

    struct AudioEmitter
    {
        std::shared_ptr<const AudioClip> clip;
        AudioPosition position{};
        float radius = 8.0f;
        float volume = 1.0f;
        bool loop = false;
        bool playing = false;
        std::size_t cursor = 0;
    };

    class IAudioSystem : public ISystem
    {
    public:
        [[nodiscard]] virtual std::shared_ptr<const AudioClip>
        LoadClip(const std::filesystem::path& path) const = 0;
        virtual void ReplaceEmitters(std::vector<AudioEmitter> emitters,
                                     AudioListener listener) noexcept = 0;
        virtual void SetListener(AudioListener listener) noexcept = 0;
        virtual void SetEmitterPosition(std::size_t emitter, AudioPosition position) noexcept = 0;
        virtual void Command(std::size_t emitter, AudioCommand command) noexcept = 0;
        [[nodiscard]] virtual bool IsPlaying(std::size_t emitter) const noexcept = 0;
    };
} // namespace Eugenix
