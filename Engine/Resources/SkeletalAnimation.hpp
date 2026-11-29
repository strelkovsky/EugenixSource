#pragma once
#include "Graphics/Scene.hpp"
#include <memory>
#include <string>

namespace Eugenix
{
    using AnimationMatrix = std::array<float, 16>;

    struct AnimationNode
    {
        std::optional<std::size_t> parent;
        std::array<float, 3> translation{};
        std::array<float, 4> rotation{0, 0, 0, 1};
        std::array<float, 3> scale{1, 1, 1};
        std::optional<AnimationMatrix> matrix;
    };

    enum class AnimationPath
    {
        Translation,
        Rotation,
        Scale
    };

    enum class AnimationInterpolation
    {
        Step,
        Linear,
        CubicSpline
    };

    struct AnimationChannel
    {
        std::size_t node;
        AnimationPath path;
        AnimationInterpolation interpolation;
        std::vector<float> times;
        std::vector<std::array<float, 4>> values;
    };

    struct AnimationClip
    {
        std::string name;
        float duration = 0;
        std::vector<AnimationChannel> channels;
    };

    struct SkinJoint
    {
        std::size_t node;
        AnimationMatrix inverseBind;
    };

    struct SkinInfluence
    {
        std::array<std::uint16_t, 4> joints;
        std::array<float, 4> weights;
    };

    struct AnimatedPrimitive
    {
        std::size_t node;
        std::optional<std::size_t> skin;
        std::shared_ptr<const std::vector<SkinInfluence>> influences;
    };

    struct SkeletalAnimation
    {
        std::vector<AnimationNode> nodes;
        std::vector<std::size_t> nodeOrder;
        std::vector<std::vector<SkinJoint>> skins;
        std::vector<AnimationClip> clips;
        // Порядок совпадает с экземплярами примитивов модели.
        std::vector<AnimatedPrimitive> primitives;
    };

    void SampleAnimation(const SkeletalAnimation& animation,
                         const AnimationClip* clip,
                         float time,
                         std::vector<AnimationNode>& pose);
    void BlendAnimationPose(std::span<const AnimationNode> source,
                            std::span<AnimationNode> destination,
                            float weight);
    void BuildAnimationMatrices(const SkeletalAnimation& animation,
                                std::span<const AnimationNode> pose,
                                std::vector<AnimationMatrix>& world);
    void SkinMesh(std::span<const MeshVertex> source,
                  std::span<const SkinInfluence> influences,
                  std::span<const AnimationMatrix> palette,
                  std::span<MeshVertex> destination);
} // namespace Eugenix
