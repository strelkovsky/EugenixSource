#include "SkeletalAnimation.hpp"
#include "Graphics/TransformMatrix.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace Eugenix
{
    namespace
    {
        using Vec4 = std::array<float, 4>;
        using Vec3 = std::array<float, 3>;

        Vec4 UnitQuaternion(Vec4 value)
        {
            const auto length =
                std::sqrt(std::inner_product(value.begin(), value.end(), value.begin(), 0.0f));
            if (length <= 1e-8f)
                return {0, 0, 0, 1};
            for (auto& component : value)
                component /= length;
            return value;
        }

        Vec4 Slerp(const Vec4& a, Vec4 b, float t)
        {
            // Меняем знак второго кватерниона, чтобы вращение шло по кратчайшей дуге.
            float dot = std::inner_product(a.begin(), a.end(), b.begin(), 0.0f);
            if (dot < 0)
            {
                dot = -dot;
                for (auto& component : b)
                    component = -component;
            }
            float weightA = 1 - t;
            float weightB = t;
            if (dot < 0.9995f)
            {
                const float angle = std::acos(dot);
                weightA = std::sin((1 - t) * angle) / std::sin(angle);
                weightB = std::sin(t * angle) / std::sin(angle);
            }
            Vec4 result;
            for (std::size_t i = 0; i < result.size(); ++i)
                result[i] = a[i] * weightA + b[i] * weightB;
            return result;
        }

        Vec4 Interpolate(const AnimationChannel& channel, float time)
        {
            const auto& times = channel.times;
            const auto& values = channel.values;
            const bool cubic = channel.interpolation == AnimationInterpolation::CubicSpline;
            const auto key = [&](std::size_t i) -> const Vec4&
            { return values[cubic ? i * 3 + 1 : i]; };
            if (time <= times.front())
                return key(0);
            if (time >= times.back())
                return key(times.size() - 1);
            const auto right =
                static_cast<std::size_t>(std::ranges::upper_bound(times, time) - times.begin());
            const auto left = right - 1;
            if (channel.interpolation == AnimationInterpolation::Step)
                return key(left);
            const float dt = times[right] - times[left];
            const float t = (time - times[left]) / dt;
            const auto& a = key(left);
            const auto& b = key(right);
            if (!cubic && channel.path == AnimationPath::Rotation)
                return Slerp(a, b, t);
            float scaleA = 1.0f - t;
            float scaleB = t;
            Vec4 result{};
            if (cubic)
            {
                const float t2 = t * t;
                const float t3 = t2 * t;
                scaleA = 2 * t3 - 3 * t2 + 1;
                scaleB = -2 * t3 + 3 * t2;
                for (std::size_t i = 0; i < 4; ++i)
                    result[i] = dt * ((t3 - 2 * t2 + t) * values[left * 3 + 2][i] +
                                      (t3 - t2) * values[right * 3][i]);
            }
            for (std::size_t i = 0; i < 4; ++i)
                result[i] += a[i] * scaleA + b[i] * scaleB;
            return result;
        }

        AnimationMatrix LocalMatrix(const AnimationNode& node)
        {
            if (node.matrix)
                return *node.matrix;
            const auto [x, y, z, w] = UnitQuaternion(node.rotation);
            const auto [sx, sy, sz] = node.scale;
            return {(1 - 2 * (y * y + z * z)) * sx,
                    2 * (x * y + w * z) * sx,
                    2 * (x * z - w * y) * sx,
                    0,
                    2 * (x * y - w * z) * sy,
                    (1 - 2 * (x * x + z * z)) * sy,
                    2 * (y * z + w * x) * sy,
                    0,
                    2 * (x * z + w * y) * sz,
                    2 * (y * z - w * x) * sz,
                    (1 - 2 * (x * x + y * y)) * sz,
                    0,
                    node.translation[0],
                    node.translation[1],
                    node.translation[2],
                    1};
        }

        Vec3 Cross(const Vec3& a, const Vec3& b)
        {
            return {
                a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        }
    } // namespace

    void SampleAnimation(const SkeletalAnimation& animation,
                         const AnimationClip* clip,
                         float time,
                         std::vector<AnimationNode>& pose)
    {
        pose = animation.nodes;
        if (clip)
            for (const auto& channel : clip->channels)
            {
                const auto value = Interpolate(channel, time);
                auto& node = pose[channel.node];
                switch (channel.path)
                {
                case AnimationPath::Translation:
                    std::copy_n(value.begin(), 3, node.translation.begin());
                    break;
                case AnimationPath::Rotation:
                    node.rotation = value;
                    break;
                case AnimationPath::Scale:
                    std::copy_n(value.begin(), 3, node.scale.begin());
                    break;
                }
            }
    }

    void BlendAnimationPose(std::span<const AnimationNode> source,
                            std::span<AnimationNode> destination,
                            float weight)
    {
        if (weight == 0)
        {
            std::ranges::copy(source, destination.begin());
            return;
        }
        // Смешиваем локальные TRS до вычисления матриц и скиннинга.
        for (std::size_t i = 0; i < destination.size(); ++i)
        {
            auto& node = destination[i];
            if (node.matrix)
                continue;
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                node.translation[axis] =
                    std::lerp(source[i].translation[axis], node.translation[axis], weight);
                node.scale[axis] = std::lerp(source[i].scale[axis], node.scale[axis], weight);
            }
            node.rotation =
                Slerp(UnitQuaternion(source[i].rotation), UnitQuaternion(node.rotation), weight);
        }
    }

    void BuildAnimationMatrices(const SkeletalAnimation& animation,
                                std::span<const AnimationNode> pose,
                                std::vector<AnimationMatrix>& world)
    {
        world.resize(pose.size());
        for (const auto i : animation.nodeOrder)
        {
            const auto local = LocalMatrix(pose[i]);
            world[i] =
                pose[i].parent ? MultiplyTransformMatrices(world[*pose[i].parent], local) : local;
        }
    }

    void SkinMesh(std::span<const MeshVertex> source,
                  std::span<const SkinInfluence> influences,
                  std::span<const AnimationMatrix> palette,
                  std::span<MeshVertex> destination)
    {
        for (std::size_t i = 0; i < source.size(); ++i)
        {
            const auto& influence = influences[i];
            AnimationMatrix skin{};
            for (std::size_t joint = 0; joint < influence.joints.size(); ++joint)
            {
                const auto& matrix = palette[influence.joints[joint]];
                for (std::size_t k = 0; k < skin.size(); ++k)
                    skin[k] += matrix[k] * influence.weights[joint];
            }
            const auto& vertex = source[i];
            auto& posed = destination[i];
            posed = vertex;
            const Vec3 x{skin[0], skin[1], skin[2]}, y{skin[4], skin[5], skin[6]},
                z{skin[8], skin[9], skin[10]};
            const auto yz = Cross(y, z), zx = Cross(z, x), xy = Cross(x, y);
            const float determinant = std::inner_product(x.begin(), x.end(), yz.begin(), 0.0f);
            // Нормаль использует обратную транспонированную матрицу, тангент — линейную часть.
            for (std::size_t axis = 0; axis < 3; ++axis)
            {
                posed.position[axis] = x[axis] * vertex.position[0] + y[axis] * vertex.position[1] +
                                       z[axis] * vertex.position[2] + skin[12 + axis];
                posed.tangent[axis] = x[axis] * vertex.tangent[0] + y[axis] * vertex.tangent[1] +
                                      z[axis] * vertex.tangent[2];
                if (std::abs(determinant) > 1e-8f)
                    posed.normal[axis] =
                        (yz[axis] * vertex.normal[0] + zx[axis] * vertex.normal[1] +
                         xy[axis] * vertex.normal[2]) /
                        determinant;
            }
            if (determinant < 0)
                posed.tangent[3] = -vertex.tangent[3];
        }
    }
} // namespace Eugenix
