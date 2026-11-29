#include "Resources/ResourceCache.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

int main(int argc, char** argv)
{
    if (argc != 2)
        return 1;
    try
    {
        Eugenix::SceneAssets assets;
        Eugenix::ResourceCache resources(assets);
        const auto path = std::filesystem::path(argv[1]);
        const auto model = resources.LoadModel(path);
        if (assets.meshes.size() < 2 || assets.materials.size() < 3)
            throw std::runtime_error("Expected multiple glTF meshes and materials");
        const auto meshCount = assets.meshes.size();
        const auto materialCount = assets.materials.size();
        const auto alias = resources.LoadModel(path.parent_path() / "." / path.filename());
        if (model.data() != alias.data() || model.size() != alias.size() ||
            assets.meshes.size() != meshCount || assets.materials.size() != materialCount)
            throw std::runtime_error("Equivalent model paths must reuse scene resources");

        bool hasTexturedMaterial = false;
        for (const auto& material : assets.materials)
        {
            const auto& pixels = material.albedo.pixels;
            for (std::size_t i = 4; i < pixels.size(); i += 4)
                hasTexturedMaterial |=
                    !std::equal(pixels.begin(), pixels.begin() + 3, pixels.begin() + i);
        }
        if (!hasTexturedMaterial)
            throw std::runtime_error("Missing embedded base-color texture");

        // Проверяем и узлы, и размещённую геометрию, чтобы не пропустить потерю трансформаций при
        // импорте.
        float bottom = 10.0f;
        float top = -10.0f;
        for (const auto& instance : model)
        {
            const auto& mesh = assets.meshes.at(instance.mesh);
            const auto& material = assets.materials.at(instance.material);
            if (!instance.nodeMatrix || mesh.indices.empty() || mesh.indices.size() % 3 != 0 ||
                material.surface.pixels.size() < 4)
                throw std::runtime_error("Invalid glTF render instance");
            if (std::any_of(mesh.indices.begin(),
                            mesh.indices.end(),
                            [&](auto index) { return index >= mesh.vertices.size(); }))
                throw std::runtime_error("Invalid glTF index");
            const auto& matrix = *instance.nodeMatrix;
            for (const auto& vertex : mesh.vertices)
            {
                const auto& [x, y, z] = vertex.position;
                const float height = x * matrix[1] + y * matrix[5] + z * matrix[9] + matrix[13];
                bottom = std::min(bottom, height);
                top = std::max(top, height);
            }
        }
        if (std::abs(bottom) > 0.01f || top < 1.3f || top > 1.6f)
            throw std::runtime_error("Unexpected placed glTF model bounds");
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
