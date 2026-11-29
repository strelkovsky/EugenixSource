#include "LevelScene.hpp"
#include "Graphics/TransformMatrix.hpp"
#include <algorithm>
#include <cmath>

namespace Eugenix
{
    std::optional<std::size_t> LevelScene::CurrentClip(std::size_t index) const
    {
        return animations_[index].clip ? animations_[index].clip
                                       : level_.animatedModels[index].clip;
    }

    double LevelScene::AnimationTime(std::size_t index, double now) const
    {
        const auto& model = level_.animatedModels[index];
        const auto& state = animations_[index];
        if (!state.playing)
            return state.stoppedAt;
        const double duration = model.asset->clips[*CurrentClip(index)].duration;
        const double elapsed = std::max(0.0, now - state.startedAt);
        return model.loop ? std::fmod(elapsed, duration) : std::min(elapsed, duration);
    }

    void LevelScene::ControlAnimation(std::size_t index,
                                      AnimationCommand command,
                                      std::string_view parameter,
                                      double at)
    {
        auto& state = animations_[index];
        const auto& model = level_.animatedModels[index];
        if (!model.clip)
            return;
        if (command == AnimationCommand::Stop)
        {
            state.stoppedAt = AnimationTime(index, at);
            state.playing = false;
            state.nextEvent.reset();
            return;
        }
        auto clip = CurrentClip(index);
        if (command == AnimationCommand::Select)
            clip = model.FindClip(parameter);
        else if (command == AnimationCommand::Toggle)
        {
            // Одноразовый клип доигрывает до крайней позы, чтобы защёлка не перескакивала.
            if (state.playing && !model.loop &&
                at - state.startedAt < model.asset->clips[*clip].duration)
                return;
            clip = state.clip == model.clip ? model.alternateClip : model.clip;
        }
        if (!clip)
            return;
        state.clip = clip;
        state.sampledAt.reset();
        state.nextEvent.reset();
        state.startedAt = at;
        state.playing = true;
        if (const auto marker = model.MarkerFor(*clip))
            state.nextEvent = at + *marker;
    }

    std::optional<std::size_t> LevelScene::NextAnimationEvent(double until) const
    {
        std::optional<std::size_t> next;
        for (std::size_t i = 0; i < animations_.size(); ++i)
        {
            const auto at = animations_[i].nextEvent;
            if (at && *at <= until && (!next || *at < *animations_[*next].nextEvent))
                next = i;
        }
        return next;
    }

    void LevelScene::EmitAnimationEvent(std::size_t index)
    {
        auto& state = animations_[index];
        const auto& model = level_.animatedModels[index];
        const double at = *state.nextEvent;
        const auto entity = *model.entity;
        const auto* output = level_.placements[entity].entityClass->output;
        // Событие ставится в общую очередь с точным временем маркера, не с концом кадра.
        EmitOutputs(EntityOutputs(level_, entity, output), at);
        state.nextEvent.reset();
        if (model.loop)
        {
            const double next = at + model.asset->clips[*CurrentClip(index)].duration;
            if (next > at)
                state.nextEvent = next;
        }
    }

    void LevelScene::UpdateAnimationPoses(double now)
    {
        std::vector<AnimationNode> pose;
        std::vector<AnimationMatrix> world;
        std::vector<std::vector<AnimationMatrix>> palettes;
        for (std::size_t index = 0; index < animations_.size(); ++index)
        {
            const auto& model = level_.animatedModels[index];
            auto& state = animations_[index];
            const auto& asset = *model.asset;
            const auto selection = CurrentClip(index);
            const auto* clip = selection ? &asset.clips[*selection] : nullptr;
            const auto time = static_cast<float>(AnimationTime(index, now));
            if (state.playing && clip && !model.loop && now - state.startedAt >= clip->duration)
            {
                state.stoppedAt = clip->duration;
                state.playing = false;
            }
            if (state.sampledAt == time)
                continue;
            state.sampledAt = time;
            SampleAnimation(asset, clip, time, pose, world);
            palettes.resize(asset.skins.size());
            for (std::size_t i = 0; i < asset.skins.size(); ++i)
            {
                auto& palette = palettes[i];
                palette.clear();
                for (const auto& joint : asset.skins[i])
                    palette.push_back(
                        MultiplyTransformMatrices(world[joint.node], joint.inverseBind));
            }

            state.vertices.resize(asset.primitives.size());
            for (std::size_t i = 0; i < asset.primitives.size(); ++i)
            {
                const auto& part = asset.primitives[i];
                auto& instance = level_.instances[model.firstInstance + i];
                if (part.skin)
                {
                    const auto& source = level_.assets.meshes[instance.mesh].vertices;
                    auto& vertices = state.vertices[i];
                    vertices.resize(source.size());
                    // Матрицы костей уже дают координаты модели. Матрица узла меша здесь не нужна.
                    SkinMesh(source, *part.influences, palettes[*part.skin], vertices);
                    instance.deformedVertices = vertices;
                    instance.nodeMatrix = model.modelLocal;
                }
                else
                    instance.nodeMatrix =
                        model.modelLocal
                            ? MultiplyTransformMatrices(*model.modelLocal, world[part.node])
                            : world[part.node];
            }
        }
    }
} // namespace Eugenix
