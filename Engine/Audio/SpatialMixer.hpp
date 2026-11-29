#pragma once
#include "IAudioSystem.hpp"
#include <span>

namespace Eugenix
{
    class SpatialMixer final
    {
    public:
        void ReplaceEmitters(std::vector<AudioEmitter> emitters, AudioListener listener) noexcept;
        void SetListener(AudioListener listener) noexcept;
        void SetEmitterPosition(std::size_t emitter, AudioPosition position) noexcept;
        void Command(std::size_t emitter, AudioCommand command) noexcept;
        [[nodiscard]] bool IsPlaying(std::size_t emitter) const noexcept;
        void Mix(std::span<float> stereo) noexcept;

    private:
        std::vector<AudioEmitter> emitters_;
        AudioListener listener_;
    };
} // namespace Eugenix
