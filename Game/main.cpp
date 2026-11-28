#include "Core/Application.hpp"
#include "Graphics/Vulkan/VulkanRenderer.hpp"
#include "Platform/SDLPlatform.hpp"
#include "DemoScene.hpp"
#include <array>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string_view>
int main(int argc, char** argv)
{
    try
    {
        std::filesystem::path modelPath;
        std::filesystem::path environmentPath;
        std::array<std::filesystem::path, 6> textures;
        std::size_t textureCount = 0;
        const auto usage = []
        {
            std::cerr << "Usage: Eugenix [--model model.gltf-or-glb] [--environment panorama.hdr] "
                         "[texture-file [normal-map-file [specular-map-file "
                         "[roughness-map-file [metallic-map-file [ao-map-file]]]]]]\n";
            return 1;
        };
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view argument = argv[i];
            if (argument == "--model" || argument == "--environment")
            {
                auto& path = argument == "--model" ? modelPath : environmentPath;
                if (!path.empty() || i + 1 == argc || std::string_view(argv[i + 1]).empty())
                    return usage();
                path = argv[++i];
                continue;
            }
            if (textureCount == textures.size())
                return usage();
            textures[textureCount++] = argv[i];
        }

        Eugenix::Application app;
        auto& systems = app.GetSystems();
        systems.Register<Eugenix::IPlatform, Eugenix::SDLPlatform>(
            Eugenix::WindowDesc{.flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN});
        systems.Register<Eugenix::IScene, Eugenix::DemoScene>(
            Eugenix::DemoMaterialPaths{.albedo = textures[0],
                                       .normal = textures[1],
                                       .specular = textures[2],
                                       .roughness = textures[3],
                                       .metallic = textures[4],
                                       .ao = textures[5]},
            modelPath,
            environmentPath);
        systems.Register<Eugenix::IRenderer, Eugenix::VulkanRenderer>();
        return app.Run();
    }
    catch (const std::exception& error)
    {
        std::cerr << "Fatal error: " << error.what() << '\n';
        return 1;
    }
}
