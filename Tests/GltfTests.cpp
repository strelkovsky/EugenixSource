#include "Graphics/GltfLoader.hpp"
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
        const auto model = Eugenix::LoadGltf(argv[1]);
        if (model.assets.meshes.size() < 2 || model.assets.materials.size() < 3)
            throw std::runtime_error("Expected multiple glTF meshes and materials");

        bool hasTexturedMaterial = false;
        for (const auto& material : model.assets.materials)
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
        for (const auto& instance : model.instances)
        {
            const auto& mesh = model.assets.meshes.at(instance.mesh);
            const auto& material = model.assets.materials.at(instance.material);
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
