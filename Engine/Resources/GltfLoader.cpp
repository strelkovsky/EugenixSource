#include "GltfLoader.hpp"
#include "FileSystem/FileIO.hpp"
#include "ImageLoader.hpp"
#include "ResourceCache.hpp"
#include "SkeletalAnimation.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <exception>
#include <limits>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

namespace Eugenix
{
    namespace
    {
        using Vec3 = std::array<float, 3>;

        std::filesystem::path Utf8Path(std::string_view path)
        {
            return std::filesystem::path(std::u8string(path.begin(), path.end()));
        }

        struct GltfFileContext
        {
            const IFileSystem* files;
            std::exception_ptr error;
        };

        cgltf_result ReadGltfFile(const cgltf_memory_options* memory,
                                  const cgltf_file_options* options,
                                  const char* path,
                                  cgltf_size* size,
                                  void** output) noexcept
        {
            auto& context = *static_cast<GltfFileContext*>(options->user_data);
            try
            {
                const auto file = OpenReadFile(Utf8Path(path), context.files);
                if (!file->Size() || *size > file->Size())
                    return cgltf_result_io_error;
                const auto count = *size ? *size : file->Size();
                const auto release = [memory](void* data)
                {
                    if (memory->free_func)
                        memory->free_func(memory->user_data, data);
                    else
                        std::free(data);
                };
                std::unique_ptr<void, decltype(release)> bytes(
                    memory->alloc_func ? memory->alloc_func(memory->user_data, count)
                                       : std::malloc(count),
                    release);
                if (!bytes)
                    return cgltf_result_out_of_memory;
                // Читаем прямо в память cgltf. Для .bin достаточно объявленного в glTF размера.
                file->ReadExact({static_cast<std::uint8_t*>(bytes.get()), count});
                *size = count;
                *output = bytes.release();
                return cgltf_result_success;
            }
            catch (...)
            {
                context.error = std::current_exception();
                return cgltf_result_io_error;
            }
        }

        void Check(cgltf_result result, const char* operation)
        {
            if (result != cgltf_result_success)
                throw std::runtime_error(std::string(operation) + " (cgltf result " +
                                         std::to_string(result) + ")");
        }

        ImageData DecodeEmbeddedTexture(const cgltf_image& image)
        {
            const std::string_view label = image.name ? image.name : "glTF texture";
            if (image.buffer_view)
            {
                const auto* bytes = cgltf_buffer_view_data(image.buffer_view);
                if (!bytes)
                    throw std::runtime_error("Missing embedded texture data");
                return DecodeImage({bytes, image.buffer_view->size}, label);
            }
            const std::string_view uri(image.uri);
            const auto comma = uri.find(',');
            if (comma == std::string_view::npos || !uri.substr(0, comma).ends_with(";base64"))
                throw std::runtime_error("Invalid image data URI");
            const auto data = uri.substr(comma + 1);
            if (data.empty() || data.size() % 4 != 0)
                throw std::runtime_error("Invalid base64 image length");
            const std::size_t padding = data.ends_with("==") ? 2 : data.ends_with('=') ? 1 : 0;
            const auto size = data.size() / 4 * 3 - padding;
            if (size > std::numeric_limits<int>::max())
                throw std::runtime_error("Embedded image is too large");
            const cgltf_options options{};
            void* bytes = nullptr;
            Check(cgltf_load_buffer_base64(&options, size, data.data(), &bytes),
                  "Cannot decode embedded image");
            const std::unique_ptr<void, decltype(&std::free)> owned(bytes, std::free);
            return DecodeImage({static_cast<const std::uint8_t*>(bytes), size}, label);
        }

        struct GltfTextures
        {
            const std::filesystem::path& modelPath;
            ResourceCache& resources;
            std::unordered_map<const cgltf_image*, ImageData> embedded;

            [[nodiscard]] const ImageData& Read(const cgltf_texture_view& view)
            {
                if (view.texcoord != 0 || view.has_transform)
                    throw std::runtime_error(
                        "Only TEXCOORD_0 without texture transforms is supported");
                const auto* image = view.texture->image;
                if (!image)
                    throw std::runtime_error("Texture requires a PNG or JPEG image");

                const std::string_view uri = image->uri ? image->uri : "";
                if (image->buffer_view || uri.starts_with("data:"))
                {
                    // Разные материалы могут ссылаться на одно встроенное изображение.
                    if (const auto entry = embedded.find(image); entry != embedded.end())
                        return entry->second;
                    return embedded.emplace(image, DecodeEmbeddedTexture(*image)).first->second;
                }
                if (!image->uri)
                    throw std::runtime_error("Missing texture URI");
                std::string decoded(uri);
                decoded.resize(cgltf_decode_uri(decoded.data()));
                const auto path = Utf8Path(decoded);
                if (path.has_root_path() || decoded.find(':') != std::string::npos ||
                    decoded.find('\0') != std::string::npos)
                    throw std::runtime_error("Texture URI must be a local relative path");
                return resources.LoadTexture(ResolveFileReference(modelPath, path));
            }
        };

        std::uint8_t ToByte(float value)
        {
            if (!std::isfinite(value))
                throw std::runtime_error("Non-finite material component");
            return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
        }

        float SrgbToLinear(float x)
        {
            return x <= 0.04045f ? x / 12.92f : std::pow((x + 0.055f) / 1.055f, 2.4f);
        }

        float LinearToSrgb(float x)
        {
            return x <= 0.0031308f ? x * 12.92f : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
        }

        Vec3 Subtract(const Vec3& a, const Vec3& b)
        {
            return {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
        }

        Vec3 Cross(const Vec3& a, const Vec3& b)
        {
            return {
                a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        }

        float Dot(const Vec3& a, const Vec3& b)
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        Vec3 Normalize(Vec3 v, const Vec3& fallback)
        {
            const float length = std::sqrt(Dot(v, v));
            if (length <= 1e-12f || !std::isfinite(length))
                return fallback;
            for (auto& x : v)
                x /= length;
            return v;
        }

        Material ReadMaterial(const cgltf_material* source, GltfTextures& textures)
        {
            if (source && (source->alpha_mode != cgltf_alpha_mode_opaque || source->unlit))
                throw std::runtime_error("Only opaque lit glTF materials are supported");
            const auto* pbr = source && source->has_pbr_metallic_roughness
                                  ? &source->pbr_metallic_roughness
                                  : nullptr;
            Material material{{{1, 1}, {255, 255, 255, 255}}, {{1, 1}, {128, 128, 255, 255}}, {}};
            const ImageData white{{1, 1}, {255, 255, 255, 255}};
            const auto& metalRough = pbr && pbr->metallic_roughness_texture.texture
                                         ? textures.Read(pbr->metallic_roughness_texture)
                                         : white;
            const auto& occlusion = source && source->occlusion_texture.texture
                                        ? textures.Read(source->occlusion_texture)
                                        : white;
            if (pbr)
            {
                if (pbr->base_color_texture.texture)
                    material.albedo = textures.Read(pbr->base_color_texture);
                // Коэффициент glTF задан в линейном RGB. Цветовая текстура хранится в sRGB.
                for (std::size_t i = 0; i < material.albedo.pixels.size(); i += 4)
                {
                    for (std::size_t c = 0; c < 3; ++c)
                    {
                        auto& channel = material.albedo.pixels[i + c];
                        const float linear = SrgbToLinear(channel / 255.0f);
                        channel = ToByte(LinearToSrgb(linear * pbr->base_color_factor[c]));
                    }
                    material.albedo.pixels[i + 3] = 255;
                }
            }
            if (source)
            {
                if (source->normal_texture.texture)
                {
                    material.normal = textures.Read(source->normal_texture);
                    const float scale = source->normal_texture.scale;
                    if (scale != 1.0f)
                    {
                        auto& pixels = material.normal.pixels;
                        for (std::size_t i = 0; i < pixels.size(); i += 4)
                        {
                            const auto n =
                                Normalize({(2.0f * pixels[i] / 255.0f - 1.0f) * scale,
                                           (2.0f * pixels[i + 1] / 255.0f - 1.0f) * scale,
                                           2.0f * pixels[i + 2] / 255.0f - 1.0f},
                                          {0, 0, 1});
                            for (std::size_t c = 0; c < 3; ++c)
                                pixels[i + c] = ToByte(n[c] * 0.5f + 0.5f);
                        }
                    }
                }
            }

            const auto extent = metalRough.pixels.size() >= occlusion.pixels.size()
                                    ? metalRough.extent
                                    : occlusion.extent;
            material.surface.extent = extent;
            material.surface.pixels.resize(static_cast<std::size_t>(extent.width) * extent.height *
                                           4);
            const float roughness = pbr ? pbr->roughness_factor : 1.0f;
            const float metallic = pbr ? pbr->metallic_factor : 1.0f;
            const float strength = source && source->occlusion_texture.texture
                                       ? source->occlusion_texture.scale
                                       : 1.0f;
            // У glTF шероховатость в G, металличность в B, а AO берётся из R отдельной карты.
            for (std::uint32_t y = 0; y < extent.height; ++y)
            {
                for (std::uint32_t x = 0; x < extent.width; ++x)
                {
                    const auto i = (static_cast<std::size_t>(y) * extent.width + x) * 4;
                    auto& pixels = material.surface.pixels;
                    pixels[i] = 255;
                    pixels[i + 1] = ToByte(SampleImageChannel(metalRough, extent, x, y, 1) /
                                           255.0f * roughness);
                    pixels[i + 2] =
                        ToByte(SampleImageChannel(metalRough, extent, x, y, 2) / 255.0f * metallic);
                    pixels[i + 3] = ToByte(std::lerp(
                        1.0f, SampleImageChannel(occlusion, extent, x, y, 0) / 255.0f, strength));
                }
            }
            return material;
        }

        template <std::size_t N, class Field>
        void ReadAttribute(const cgltf_accessor& accessor,
                           std::vector<MeshVertex>& vertices,
                           Field field)
        {
            if (cgltf_num_components(accessor.type) != N || accessor.count != vertices.size() ||
                accessor.count > std::numeric_limits<std::size_t>::max() / N)
                throw std::runtime_error("Invalid vertex attribute layout");
            std::vector<float> values(accessor.count * N);
            if (cgltf_accessor_unpack_floats(&accessor, values.data(), values.size()) !=
                    values.size() ||
                !std::all_of(
                    values.begin(), values.end(), [](float x) { return std::isfinite(x); }))
                throw std::runtime_error("Cannot read vertex attribute");
            for (std::size_t i = 0; i < vertices.size(); ++i)
                std::copy_n(values.data() + i * N, N, (vertices[i].*field).data());
        }

        std::array<float, 4> VertexTangent(const Vec3& normal, const Vec3& u, const Vec3& v)
        {
            const Vec3 axis = std::abs(normal[1]) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0};
            const auto fallback = Normalize(Cross(axis, normal), {1, 0, 0});
            const float projection = Dot(u, normal);
            const auto tangent = Normalize({u[0] - normal[0] * projection,
                                            u[1] - normal[1] * projection,
                                            u[2] - normal[2] * projection},
                                           fallback);
            return {tangent[0],
                    tangent[1],
                    tangent[2],
                    Dot(Cross(normal, tangent), v) < 0.0f ? -1.0f : 1.0f};
        }

        std::vector<float> ReadFloatData(const cgltf_accessor& accessor, cgltf_type type)
        {
            if (accessor.type != type || !accessor.count ||
                accessor.count >
                    std::numeric_limits<std::size_t>::max() / cgltf_num_components(type))
                throw std::runtime_error("Invalid animation or skin accessor dimensions");
            std::vector<float> values(accessor.count * cgltf_num_components(type));
            if (cgltf_accessor_unpack_floats(&accessor, values.data(), values.size()) !=
                    values.size() ||
                !std::ranges::all_of(values, [](float value) { return std::isfinite(value); }))
                throw std::runtime_error("Cannot read animation or skin accessor");
            return values;
        }

        std::vector<SkinInfluence> ReadInfluences(const cgltf_primitive& primitive,
                                                  std::size_t count)
        {
            const auto* joints = cgltf_find_accessor(&primitive, cgltf_attribute_type_joints, 0);
            const auto* weights = cgltf_find_accessor(&primitive, cgltf_attribute_type_weights, 0);
            if (!joints && !weights)
                return {};
            if (!joints || !weights || joints->count != count || weights->count != count ||
                (joints->component_type != cgltf_component_type_r_8u &&
                 joints->component_type != cgltf_component_type_r_16u) ||
                joints->normalized ||
                cgltf_find_accessor(&primitive, cgltf_attribute_type_joints, 1) ||
                cgltf_find_accessor(&primitive, cgltf_attribute_type_weights, 1))
                throw std::runtime_error(
                    "Skin requires JOINTS_0 and WEIGHTS_0 with up to four influences");
            const auto ids = ReadFloatData(*joints, cgltf_type_vec4);
            const auto values = ReadFloatData(*weights, cgltf_type_vec4);
            std::vector<SkinInfluence> influences(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                auto& influence = influences[i];
                std::copy_n(values.begin() + i * 4, 4, influence.weights.begin());
                const float sum =
                    std::accumulate(influence.weights.begin(), influence.weights.end(), 0.0f);
                if (!(sum > 0) || !std::isfinite(sum) || std::ranges::min(influence.weights) < 0)
                    throw std::runtime_error("Invalid skin weights");
                for (std::size_t j = 0; j < 4; ++j)
                {
                    influence.joints[j] = static_cast<std::uint16_t>(ids[i * 4 + j]);
                    influence.weights[j] /= sum;
                }
            }
            return influences;
        }

        Mesh AddMissingBasis(Mesh mesh,
                             std::vector<SkinInfluence>& skin,
                             bool hasNormals,
                             bool hasTangents,
                             bool normalMapped)
        {
            if (hasNormals && hasTangents)
                return mesh;
            if (hasNormals && !normalMapped)
            {
                for (auto& vertex : mesh.vertices)
                    vertex.tangent = VertexTangent(Normalize(vertex.normal, {0, 1, 0}), {}, {});
                return mesh;
            }

            // Разворачиваем треугольники, чтобы плоские нормали и тангенты не смешивались на швах.
            Mesh expanded;
            expanded.vertices.reserve(mesh.indices.size());
            for (std::size_t i = 0; i < mesh.indices.size(); i += 3)
            {
                std::array triangle{mesh.vertices[mesh.indices[i]],
                                    mesh.vertices[mesh.indices[i + 1]],
                                    mesh.vertices[mesh.indices[i + 2]]};
                const auto e1 = Subtract(triangle[1].position, triangle[0].position);
                const auto e2 = Subtract(triangle[2].position, triangle[0].position);
                const auto faceNormal = Normalize(Cross(e1, e2), {0, 1, 0});
                const float du1 = triangle[1].uv[0] - triangle[0].uv[0];
                const float dv1 = triangle[1].uv[1] - triangle[0].uv[1];
                const float du2 = triangle[2].uv[0] - triangle[0].uv[0];
                const float dv2 = triangle[2].uv[1] - triangle[0].uv[1];
                const float determinant = du1 * dv2 - du2 * dv1;
                Vec3 u{};
                Vec3 v{};
                if (std::abs(determinant) > 1e-12f)
                {
                    for (std::size_t c = 0; c < 3; ++c)
                    {
                        u[c] = (e1[c] * dv2 - e2[c] * dv1) / determinant;
                        v[c] = (e2[c] * du1 - e1[c] * du2) / determinant;
                    }
                }
                for (auto& vertex : triangle)
                {
                    vertex.normal = hasNormals ? Normalize(vertex.normal, faceNormal) : faceNormal;
                    vertex.tangent = VertexTangent(vertex.normal, u, v);
                    expanded.vertices.push_back(vertex);
                }
            }
            expanded.indices.resize(expanded.vertices.size());
            std::iota(expanded.indices.begin(), expanded.indices.end(), 0u);
            if (!skin.empty())
            {
                // Дублированная вершина сохраняет веса исходной вершины треугольника.
                std::vector<SkinInfluence> expandedSkin;
                expandedSkin.reserve(mesh.indices.size());
                for (const auto index : mesh.indices)
                    expandedSkin.push_back(skin[index]);
                skin = std::move(expandedSkin);
            }
            return expanded;
        }

        Mesh ReadMesh(const cgltf_primitive& primitive, std::vector<SkinInfluence>& influences)
        {
            if (primitive.type != cgltf_primitive_type_triangles || primitive.targets_count ||
                primitive.has_draco_mesh_compression)
                throw std::runtime_error(
                    "Only triangle-list glTF primitives without morph targets are supported");
            const auto* positions =
                cgltf_find_accessor(&primitive, cgltf_attribute_type_position, 0);
            const auto* normals = cgltf_find_accessor(&primitive, cgltf_attribute_type_normal, 0);
            const auto* uv = cgltf_find_accessor(&primitive, cgltf_attribute_type_texcoord, 0);
            const auto* tangents = cgltf_find_accessor(&primitive, cgltf_attribute_type_tangent, 0);
            constexpr auto limit = std::numeric_limits<std::uint32_t>::max();
            if (!positions || !positions->count || positions->count > limit)
                throw std::runtime_error("Missing or invalid POSITION accessor");
            influences = ReadInfluences(primitive, positions->count);
            Mesh mesh;
            mesh.vertices.resize(positions->count);
            ReadAttribute<3>(*positions, mesh.vertices, &MeshVertex::position);
            if (normals)
                ReadAttribute<3>(*normals, mesh.vertices, &MeshVertex::normal);
            if (uv)
                ReadAttribute<2>(*uv, mesh.vertices, &MeshVertex::uv);
            if (normals && tangents)
                ReadAttribute<4>(*tangents, mesh.vertices, &MeshVertex::tangent);

            const auto indexCount = primitive.indices ? primitive.indices->count : positions->count;
            if (!indexCount || indexCount > limit || indexCount % 3 != 0)
                throw std::runtime_error("Invalid triangle index count");
            mesh.indices.resize(indexCount);
            if (primitive.indices)
            {
                if (primitive.indices->is_sparse ||
                    cgltf_accessor_unpack_indices(primitive.indices,
                                                  mesh.indices.data(),
                                                  sizeof(std::uint32_t),
                                                  indexCount) != indexCount)
                    throw std::runtime_error("Cannot read index accessor");
            }
            else
                std::iota(mesh.indices.begin(), mesh.indices.end(), 0u);
            if (std::any_of(mesh.indices.begin(),
                            mesh.indices.end(),
                            [&](auto index) { return index >= mesh.vertices.size(); }))
                throw std::runtime_error("Vertex index is out of range");
            const bool normalMapped =
                primitive.material && primitive.material->normal_texture.texture;
            const auto* material = primitive.material;
            if (!uv && material &&
                (normalMapped || material->occlusion_texture.texture ||
                 (material->has_pbr_metallic_roughness &&
                  (material->pbr_metallic_roughness.base_color_texture.texture ||
                   material->pbr_metallic_roughness.metallic_roughness_texture.texture))))
                throw std::runtime_error("Textured primitive requires TEXCOORD_0");
            return AddMissingBasis(
                std::move(mesh), influences, normals != nullptr, tangents != nullptr, normalMapped);
        }

        SkeletalAnimation ReadRig(const cgltf_data& data)
        {
            SkeletalAnimation rig;
            rig.nodes.resize(data.nodes_count);
            for (std::size_t i = 0; i < data.nodes_count; ++i)
            {
                const auto& node = data.nodes[i];
                auto& dst = rig.nodes[i];
                if (node.parent)
                    dst.parent = node.parent - data.nodes;
                else
                    rig.nodeOrder.push_back(i);
                std::ranges::copy(node.translation, dst.translation.begin());
                std::ranges::copy(node.rotation, dst.rotation.begin());
                std::ranges::copy(node.scale, dst.scale.begin());
                if (node.has_matrix)
                    std::ranges::copy(node.matrix, dst.matrix.emplace().begin());
            }
            // Сначала перечисляем родителей, затем дочерние узлы, включая кости без меша.
            for (std::size_t i = 0; i < rig.nodeOrder.size(); ++i)
            {
                const auto& node = data.nodes[rig.nodeOrder[i]];
                for (std::size_t j = 0; j < node.children_count; ++j)
                    rig.nodeOrder.push_back(node.children[j] - data.nodes);
            }
            if (rig.nodeOrder.size() != data.nodes_count)
                throw std::runtime_error("Invalid glTF node hierarchy");

            constexpr AnimationMatrix identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
            for (std::size_t i = 0; i < data.skins_count; ++i)
            {
                const auto& skin = data.skins[i];
                auto& joints = rig.skins.emplace_back();
                std::vector<float> inverseBind;
                if (const auto* accessor = skin.inverse_bind_matrices)
                {
                    if (accessor->count < skin.joints_count ||
                        accessor->component_type != cgltf_component_type_r_32f)
                        throw std::runtime_error("Invalid inverse bind matrices");
                    inverseBind = ReadFloatData(*accessor, cgltf_type_mat4);
                }
                for (std::size_t j = 0; j < skin.joints_count; ++j)
                {
                    auto& joint = joints.emplace_back(
                        SkinJoint{static_cast<std::size_t>(skin.joints[j] - data.nodes), identity});
                    if (!inverseBind.empty())
                        std::copy_n(inverseBind.begin() + j * 16, 16, joint.inverseBind.begin());
                }
            }
            for (std::size_t i = 0; i < data.animations_count; ++i)
            {
                const auto& animation = data.animations[i];
                auto& clip = rig.clips.emplace_back(AnimationClip{
                    animation.name ? animation.name : "animation_" + std::to_string(i)});
                for (std::size_t j = 0; j < animation.channels_count; ++j)
                {
                    const auto& source = animation.channels[j];
                    if (!source.target_node)
                        continue;
                    if (source.target_node->has_matrix)
                        throw std::runtime_error("Animated node must use TRS");
                    const auto& sampler = *source.sampler;
                    auto& channel = clip.channels.emplace_back();
                    channel.node = source.target_node - data.nodes;
                    switch (source.target_path)
                    {
                    case cgltf_animation_path_type_translation:
                        channel.path = AnimationPath::Translation;
                        break;
                    case cgltf_animation_path_type_rotation:
                        channel.path = AnimationPath::Rotation;
                        break;
                    case cgltf_animation_path_type_scale:
                        channel.path = AnimationPath::Scale;
                        break;
                    default:
                        throw std::runtime_error("Only TRS animation channels are supported");
                    }
                    switch (sampler.interpolation)
                    {
                    case cgltf_interpolation_type_step:
                        channel.interpolation = AnimationInterpolation::Step;
                        break;
                    case cgltf_interpolation_type_linear:
                        channel.interpolation = AnimationInterpolation::Linear;
                        break;
                    case cgltf_interpolation_type_cubic_spline:
                        channel.interpolation = AnimationInterpolation::CubicSpline;
                        break;
                    default:
                        throw std::runtime_error("Unknown animation interpolation");
                    }
                    channel.times = ReadFloatData(*sampler.input, cgltf_type_scalar);
                    if (channel.times.front() < 0 ||
                        std::ranges::adjacent_find(channel.times, std::greater_equal{}) !=
                            channel.times.end())
                        throw std::runtime_error("Animation key times must be strictly increasing");
                    const bool rotation = channel.path == AnimationPath::Rotation;
                    const auto values = ReadFloatData(*sampler.output,
                                                      rotation ? cgltf_type_vec4 : cgltf_type_vec3);
                    const std::size_t components = rotation ? 4 : 3;
                    const auto count = values.size() / components;
                    const auto factor =
                        channel.interpolation == AnimationInterpolation::CubicSpline ? 3u : 1u;
                    if (count % factor != 0 || count / factor != channel.times.size())
                        throw std::runtime_error(
                            "Animation sampler has the wrong number of values");
                    channel.values.resize(count);
                    for (std::size_t k = 0; k < count; ++k)
                        std::copy_n(
                            values.begin() + k * components, components, channel.values[k].begin());
                    clip.duration = std::max(clip.duration, channel.times.back());
                }
            }
            return rig;
        }
    } // namespace

    GltfModel
    LoadGltf(const std::filesystem::path& path, const IFileSystem* files, ResourceCache& resources)
    {
        const auto utf8 = path.generic_u8string();
        const std::string label(utf8.begin(), utf8.end());
        try
        {
            cgltf_options options{};
            GltfFileContext context{files};
            options.file.read = &ReadGltfFile;
            options.file.user_data = &context;
            cgltf_data* parsed = nullptr;
            const auto parsedResult = cgltf_parse_file(&options, label.c_str(), &parsed);
            if (context.error)
                std::rethrow_exception(context.error);
            Check(parsedResult, "Cannot parse model");
            const std::unique_ptr<cgltf_data, decltype(&cgltf_free)> data(parsed, cgltf_free);
            if (data->extensions_required_count)
                throw std::runtime_error(std::string("Unsupported required extension: ") +
                                         data->extensions_required[0]);
            const auto bufferResult = cgltf_load_buffers(&options, data.get(), label.c_str());
            if (context.error)
                std::rethrow_exception(context.error);
            Check(bufferResult, "Cannot load model buffers");
            Check(cgltf_validate(data.get()), "Invalid model data");

            std::vector<const cgltf_node*> pending;
            const auto* scene = data->scene          ? data->scene
                                : data->scenes_count ? &data->scenes[0]
                                                     : nullptr;
            if (scene)
            {
                for (std::size_t i = scene->nodes_count; i > 0; --i)
                    pending.push_back(scene->nodes[i - 1]);
            }
            else
            {
                for (std::size_t i = data->nodes_count; i > 0; --i)
                {
                    if (!data->nodes[i - 1].parent)
                        pending.push_back(&data->nodes[i - 1]);
                }
            }

            GltfModel result;
            std::shared_ptr<SkeletalAnimation> rig;
            if (data->skins_count || data->animations_count)
                rig = std::make_shared<SkeletalAnimation>(ReadRig(*data));
            GltfTextures textures{path, resources, {}};
            std::unordered_map<const cgltf_primitive*, std::size_t> meshes;
            std::vector<std::shared_ptr<const std::vector<SkinInfluence>>> meshInfluences;
            std::unordered_map<const cgltf_material*, std::size_t> materials;
            while (!pending.empty())
            {
                const auto* node = pending.back();
                pending.pop_back();
                for (std::size_t i = node->children_count; i > 0; --i)
                    pending.push_back(node->children[i - 1]);
                if (!node->mesh)
                    continue;
                if (node->has_mesh_gpu_instancing)
                    throw std::runtime_error("glTF instancing extension is unsupported");

                // Меш загружается один раз, каждый узел сохраняет свою накопленную матрицу.
                std::array<float, 16> matrix{};
                cgltf_node_transform_world(node, matrix.data());
                if (!std::all_of(
                        matrix.begin(), matrix.end(), [](float x) { return std::isfinite(x); }))
                    throw std::runtime_error("Invalid node transform");
                const Vec3 x{matrix[0], matrix[1], matrix[2]};
                const Vec3 y{matrix[4], matrix[5], matrix[6]};
                const Vec3 z{matrix[8], matrix[9], matrix[10]};
                if (!rig && Dot(Cross(x, y), z) == 0.0f)
                    continue;
                for (std::size_t i = 0; i < node->mesh->primitives_count; ++i)
                {
                    const auto& primitive = node->mesh->primitives[i];
                    const auto [mesh, newMesh] =
                        meshes.try_emplace(&primitive, result.meshes.size());
                    if (newMesh)
                    {
                        std::vector<SkinInfluence> influences;
                        result.meshes.push_back(ReadMesh(primitive, influences));
                        meshInfluences.push_back(
                            influences.empty() ? nullptr
                                               : std::make_shared<const std::vector<SkinInfluence>>(
                                                     std::move(influences)));
                    }
                    if (rig)
                    {
                        auto& part = rig->primitives.emplace_back(
                            AnimatedPrimitive{static_cast<std::size_t>(node - data->nodes)});
                        if (node->skin)
                        {
                            part.skin = node->skin - data->skins;
                            part.influences = meshInfluences[mesh->second];
                            const auto joints = node->skin->joints_count;
                            if (!part.influences ||
                                std::ranges::any_of(
                                    *part.influences,
                                    [joints](const auto& influence)
                                    { return std::ranges::max(influence.joints) >= joints; }))
                                throw std::runtime_error("Skin joint index is out of range");
                        }
                    }
                    const auto [material, newMaterial] =
                        materials.try_emplace(primitive.material, result.materials.size());
                    if (newMaterial)
                        result.materials.push_back(ReadMaterial(primitive.material, textures));
                    result.instances.push_back(
                        {.mesh = mesh->second,
                         .material = material->second,
                         .nodeMatrix = node->skin ? std::nullopt : std::optional{matrix}});
                }
            }
            if (result.instances.empty())
                throw std::runtime_error("Scene has no renderable meshes");
            result.animation = std::move(rig);
            return result;
        }
        catch (const std::runtime_error& error)
        {
            throw std::runtime_error("glTF " + label + ": " + error.what());
        }
    }
} // namespace Eugenix
