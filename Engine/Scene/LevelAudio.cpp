#include "LevelScene.hpp"
#include "FileSystem/FileIO.hpp"
#include <unordered_map>

namespace Eugenix
{
    std::vector<AudioEmitter> LevelScene::PrepareAudio()
    {
        std::vector<AudioEmitter> emitters;
        if (!audio_)
            return emitters;
        std::unordered_map<std::filesystem::path, std::shared_ptr<const AudioClip>> clips;
        for (std::size_t i = 0; i < level_.placements.size(); ++i)
        {
            auto& placement = level_.placements[i];
            if (!placement.sound)
                continue;
            const auto& sound = *placement.sound;
            const auto reference =
                std::filesystem::path(std::u8string(sound.file.begin(), sound.file.end()));
            const auto path = ResolveFileReference(path_, reference);
            const auto [clip, inserted] = clips.try_emplace(path);
            if (inserted)
                clip->second = audio_->LoadClip(path);
            placement.audioEmitter = emitters.size();
            auto position = level_.entities[i].transform->position;
            bool playing = sound.loop && !sound.startSilent;
            if (level_.entities[i].kind == InspectionEntityKind::Door)
            {
                const auto index = placement.objectIndex;
                position = level_.instances[level_.doors[index].firstInstance].transform.position;
                playing = doors_[index].motorPlaying;
            }
            emitters.push_back({.clip = clip->second,
                                .position = position,
                                .radius = sound.radius,
                                .volume = sound.volume,
                                .loop = sound.loop,
                                .playing = playing});
        }
        return emitters;
    }

    AudioListener LevelScene::GetAudioListener() const
    {
        const auto camera = camera_.GetCamera({});
        const auto& view = camera.view;
        AudioListener listener{.right = {view[0], view[4], view[8]}};
        // Обратное преобразование вида даёт положение слушателя в мировых координатах.
        for (std::size_t axis = 0; axis < listener.position.size(); ++axis)
            listener.position[axis] = -(view[axis * 4] * view[12] + view[axis * 4 + 1] * view[13] +
                                        view[axis * 4 + 2] * view[14]);
        return listener;
    }
} // namespace Eugenix
