#include "Core/Application.hpp"
#include "FileSystem/FileSystemModule.hpp"
#include "Graphics/Vulkan/VulkanRenderer.hpp"
#include "Input/SDLInputSystem.hpp"
#include "Platform/SDLPlatform.hpp"
#include "Scene/LevelScene.hpp"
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
        std::filesystem::path levelPath;
        std::array<std::filesystem::path, 6> textures;
        std::size_t textureCount = 0;
        const auto usage = []
        {
            std::cerr << "Usage: Eugenix [--level level.json] [--environment panorama.hdr]\n"
                         "       Eugenix [--model model.gltf-or-glb] [--environment panorama.hdr] "
                         "[texture-file [normal-map-file [specular-map-file "
                         "[roughness-map-file [metallic-map-file [ao-map-file]]]]]]\n";
            return 1;
        };
        for (int i = 1; i < argc; ++i)
        {
            const std::string_view argument = argv[i];
            std::filesystem::path* option = nullptr;
            if (argument == "--model")
                option = &modelPath;
            else if (argument == "--environment")
                option = &environmentPath;
            else if (argument == "--level")
                option = &levelPath;
            if (option)
            {
                if (!option->empty() || i + 1 == argc || std::string_view(argv[i + 1]).empty() ||
                    std::string_view(argv[i + 1]).starts_with("--"))
                    return usage();
                *option = argv[++i];
                continue;
            }
            if (textureCount == textures.size())
                return usage();
            textures[textureCount++] = argv[i];
        }
        if (!levelPath.empty() && (!modelPath.empty() || textureCount != 0))
            return usage();

        Eugenix::Application app;
        auto& systems = app.GetSystems();
        auto& files = systems.RegisterFromFactory<Eugenix::IFileSystem>(&Eugenix::CreateInterface,
                                                                        Eugenix::FileSystemVersion);
        files.Mount(Eugenix::AssetsMount,
                    Eugenix::SDLPlatform::GetApplicationDataDirectory() / "Assets");
        systems.Register<Eugenix::IPlatform, Eugenix::SDLPlatform>(
            Eugenix::WindowDesc{.flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN});
        systems.Register<Eugenix::IInputSystem, Eugenix::SDLInputSystem>();
        if (!levelPath.empty())
            systems.Register<Eugenix::IScene, Eugenix::LevelScene>(levelPath, environmentPath);
        else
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
