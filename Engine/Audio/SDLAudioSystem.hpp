#pragma once
#include "SpatialMixer.hpp"
#include <SDL3/SDL_audio.h>

namespace Eugenix
{
    class IFileSystem;

    class SDLAudioSystem final : public IAudioSystem
    {
    public:
        bool Initialize(SystemRegistry& systems) override;
        void Shutdown() noexcept override;

        [[nodiscard]] std::shared_ptr<const AudioClip>
        LoadClip(const std::filesystem::path& path) const override;
        void ReplaceEmitters(std::vector<AudioEmitter> emitters,
                             AudioListener listener) noexcept override;
        void SetListener(AudioListener listener) noexcept override;
        void SetEmitterPosition(std::size_t emitter, AudioPosition position) noexcept override;
        void Command(std::size_t emitter, AudioCommand command) noexcept override;
        [[nodiscard]] bool IsPlaying(std::size_t emitter) const noexcept override;
        [[nodiscard]] bool HasOutput() const noexcept
        {
            return stream_ != nullptr;
        }

    private:
        static void SDLCALL FeedAudio(void* data, SDL_AudioStream* stream, int needed, int queued);

        const IFileSystem* files_ = nullptr;
        SDL_AudioStream* stream_ = nullptr;
        bool initialized_ = false;
        SpatialMixer mixer_;
    };
} // namespace Eugenix
