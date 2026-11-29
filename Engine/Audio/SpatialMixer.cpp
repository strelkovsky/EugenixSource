#include "SpatialMixer.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace Eugenix
{
    void SpatialMixer::ReplaceEmitters(std::vector<AudioEmitter> emitters,
                                       AudioListener listener) noexcept
    {
        emitters_ = std::move(emitters);
        listener_ = listener;
    }

    void SpatialMixer::SetListener(AudioListener listener) noexcept
    {
        listener_ = listener;
    }

    void SpatialMixer::SetEmitterPosition(std::size_t emitter, AudioPosition position) noexcept
    {
        if (emitter < emitters_.size())
            emitters_[emitter].position = position;
    }

    bool SpatialMixer::IsPlaying(std::size_t emitter) const noexcept
    {
        return emitter < emitters_.size() && emitters_[emitter].playing;
    }

    void SpatialMixer::Command(std::size_t emitter, AudioCommand command) noexcept
    {
        if (emitter >= emitters_.size())
            return;
        auto& voice = emitters_[emitter];
        if (!voice.clip || voice.clip->samples.empty())
            return;
        if (command == AudioCommand::Stop || (command == AudioCommand::Toggle && voice.playing))
        {
            voice.playing = false;
            return;
        }
        // Повторная команда сохраняет фазу зацикленного звука. Щелчок можно проиграть заново.
        if (!voice.playing || !voice.loop)
        {
            voice.cursor = 0;
            voice.playing = true;
        }
    }

    void SpatialMixer::Mix(std::span<float> stereo) noexcept
    {
        std::ranges::fill(stereo, 0.0f);
        for (auto& voice : emitters_)
        {
            if (!voice.playing || !voice.clip || voice.clip->samples.empty())
                continue;
            const auto& samples = voice.clip->samples;
            const double dx = static_cast<double>(voice.position[0]) - listener_.position[0];
            const double dy = static_cast<double>(voice.position[1]) - listener_.position[1];
            const double dz = static_cast<double>(voice.position[2]) - listener_.position[2];
            const double distance = std::hypot(dx, dy, dz);
            const auto& right = listener_.right;
            const float pan =
                distance > 0.0f
                    ? static_cast<float>(std::clamp(
                          (dx * right[0] + dy * right[1] + dz * right[2]) / distance, -1.0, 1.0))
                    : 0.0f;
            const float falloff =
                voice.radius > distance ? static_cast<float>(1.0 - distance / voice.radius) : 0.0f;
            const float gain = voice.volume * falloff * falloff;
            const float left = gain * std::sqrt(0.5f * (1.0f - pan));
            const float rightGain = gain * std::sqrt(0.5f * (1.0f + pan));
            // Даже за пределами радиуса курсор продолжает двигаться.
            for (std::size_t i = 0; i + 1 < stereo.size(); i += 2)
            {
                const float sample = samples[voice.cursor++];
                stereo[i] += sample * left;
                stereo[i + 1] += sample * rightGain;
                if (voice.cursor == samples.size())
                {
                    voice.cursor = 0;
                    if (!voice.loop)
                    {
                        voice.playing = false;
                        break;
                    }
                }
            }
        }
        for (auto& sample : stereo)
            sample = std::clamp(sample, -1.0f, 1.0f);
    }
} // namespace Eugenix
