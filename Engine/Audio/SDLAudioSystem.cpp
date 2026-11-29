#include "SDLAudioSystem.hpp"
#include "Core/Log.hpp"
#include "Core/SystemRegistry.hpp"
#include "FileSystem/FileIO.hpp"
#include <SDL3/SDL_init.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Eugenix
{
    namespace
    {
        constexpr SDL_AudioSpec Stereo{SDL_AUDIO_F32, 2, AudioSampleRate};
        constexpr SDL_AudioSpec Mono{SDL_AUDIO_F32, 1, AudioSampleRate};

        class StreamLock final
        {
        public:
            explicit StreamLock(SDL_AudioStream* stream) noexcept : stream_(stream)
            {
                if (stream_)
                    SDL_LockAudioStream(stream_);
            }

            ~StreamLock()
            {
                if (stream_)
                    SDL_UnlockAudioStream(stream_);
            }

            StreamLock(const StreamLock&) = delete;
            StreamLock& operator=(const StreamLock&) = delete;

        private:
            SDL_AudioStream* stream_;
        };
    } // namespace

    bool SDLAudioSystem::Initialize(SystemRegistry& systems)
    {
        files_ = systems.TryGet<IFileSystem>();
        initialized_ = SDL_InitSubSystem(SDL_INIT_AUDIO);
        if (initialized_)
            stream_ = SDL_OpenAudioDeviceStream(
                SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &Stereo, &SDLAudioSystem::FeedAudio, this);
        if (stream_ && SDL_ResumeAudioStreamDevice(stream_))
            return true;

        Log(LogLevel::Warning, "Audio", std::string("Audio device unavailable: ") + SDL_GetError());
        if (stream_)
            SDL_DestroyAudioStream(std::exchange(stream_, nullptr));
        return true;
    }

    void SDLAudioSystem::Shutdown() noexcept
    {
        if (stream_)
            SDL_DestroyAudioStream(std::exchange(stream_, nullptr));
        mixer_.ReplaceEmitters({}, {});
        if (std::exchange(initialized_, false))
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        files_ = nullptr;
    }

    std::shared_ptr<const AudioClip>
    SDLAudioSystem::LoadClip(const std::filesystem::path& path) const
    {
        const auto bytes = ReadWholeFile(path, files_, 64u * 1024u * 1024u);
        auto* io = SDL_IOFromConstMem(bytes.data(), bytes.size());
        SDL_AudioSpec source{};
        Uint8* pcm = nullptr;
        Uint32 size = 0;
        if (!io || !SDL_LoadWAV_IO(io, true, &source, &pcm, &size))
            throw std::runtime_error("Cannot decode WAV " + path.string() + ": " + SDL_GetError());
        const std::unique_ptr<Uint8, decltype(&SDL_free)> decoded(pcm, SDL_free);
        if (!size || size > static_cast<Uint32>(std::numeric_limits<int>::max()))
            throw std::runtime_error("Empty or oversized WAV: " + path.string());

        Uint8* samples = nullptr;
        int convertedSize = 0;
        if (!SDL_ConvertAudioSamples(
                &source, decoded.get(), static_cast<int>(size), &Mono, &samples, &convertedSize))
            throw std::runtime_error("Cannot convert WAV " + path.string() + ": " + SDL_GetError());
        const std::unique_ptr<Uint8, decltype(&SDL_free)> converted(samples, SDL_free);
        if (convertedSize <= 0 || convertedSize % sizeof(float) != 0)
            throw std::runtime_error("Invalid PCM data in WAV: " + path.string());
        auto clip = std::make_shared<AudioClip>();
        clip->samples.resize(static_cast<std::size_t>(convertedSize) / sizeof(float));
        std::memcpy(clip->samples.data(), converted.get(), static_cast<std::size_t>(convertedSize));
        if (!std::ranges::all_of(clip->samples, [](float sample) { return std::isfinite(sample); }))
            throw std::runtime_error("Non-finite PCM sample in WAV: " + path.string());
        return clip;
    }

    void SDLAudioSystem::ReplaceEmitters(std::vector<AudioEmitter> emitters,
                                         AudioListener listener) noexcept
    {
        const StreamLock lock(stream_);
        mixer_.ReplaceEmitters(std::move(emitters), listener);
        // Поток может хранить образцы предыдущей карты, даже когда все её источники удалены.
        if (stream_)
            SDL_ClearAudioStream(stream_);
    }

    void SDLAudioSystem::SetListener(AudioListener listener) noexcept
    {
        const StreamLock lock(stream_);
        mixer_.SetListener(listener);
    }

    void SDLAudioSystem::SetEmitterPosition(std::size_t emitter, AudioPosition position) noexcept
    {
        const StreamLock lock(stream_);
        mixer_.SetEmitterPosition(emitter, position);
    }

    void SDLAudioSystem::Command(std::size_t emitter, AudioCommand command) noexcept
    {
        const StreamLock lock(stream_);
        mixer_.Command(emitter, command);
    }

    bool SDLAudioSystem::IsPlaying(std::size_t emitter) const noexcept
    {
        const StreamLock lock(stream_);
        return mixer_.IsPlaying(emitter);
    }

    void SDLCALL SDLAudioSystem::FeedAudio(void* data, SDL_AudioStream* stream, int needed, int)
    {
        auto& mixer = static_cast<SDLAudioSystem*>(data)->mixer_;
        constexpr int frameBytes = 2 * sizeof(float);
        int frames = needed / frameBytes + (needed % frameBytes != 0);
        std::array<float, 2048> buffer;
        // SDL уже удерживает блокировку потока на звуковом потоке.
        while (frames > 0)
        {
            const int count = std::min(frames, static_cast<int>(buffer.size() / 2));
            mixer.Mix(std::span{buffer}.first(static_cast<std::size_t>(count) * 2));
            if (!SDL_PutAudioStreamData(stream, buffer.data(), count * frameBytes))
                return;
            frames -= count;
        }
    }
} // namespace Eugenix
