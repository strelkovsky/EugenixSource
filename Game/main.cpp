#include "Core/Application.hpp"
#include "Audio/SDLAudioSystem.hpp"
#include "Core/Log.hpp"
#include "Debug/DebugConsole.hpp"
#include "Debug/ImGuiTools.hpp"
#include "FileSystem/FileSystemModule.hpp"
#include "Graphics/Vulkan/VulkanRenderer.hpp"
#include "Input/SDLInputSystem.hpp"
#include "Platform/SDLPlatform.hpp"
#include "GameModuleLoader.hpp"
#include "IGameModule.hpp"
#include <exception>
#include <filesystem>
#include <iostream>
#include <string_view>
int main(int argc, char** argv)
{
    try
    {
        Eugenix::GameLaunchOptions options{.log = &Eugenix::Log};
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
                option = &options.modelPath;
            else if (argument == "--environment")
                option = &options.environmentPath;
            else if (argument == "--level")
                option = &options.levelPath;
            if (option)
            {
                if (!option->empty() || i + 1 == argc || std::string_view(argv[i + 1]).empty() ||
                    std::string_view(argv[i + 1]).starts_with("--"))
                    return usage();
                *option = argv[++i];
                continue;
            }
            if (textureCount == options.textures.size())
                return usage();
            options.textures[textureCount++] = argv[i];
        }
        if (!options.levelPath.empty() && (!options.modelPath.empty() || textureCount != 0))
            return usage();

        // Библиотека остаётся загруженной до уничтожения приложения и реестра.
        const Eugenix::GameModuleLoader gameModule;
        Eugenix::Application app;
        app.SetLevelTransition(gameModule.GetLevelTransition());
        app.SetLevelSession(gameModule.GetLevelSession(),
                            Eugenix::SDLPlatform::GetUserDataDirectory() / "Saves");
        auto& systems = app.GetSystems();
        auto& files = systems.RegisterFromFactory<Eugenix::IFileSystem>(&Eugenix::CreateInterface,
                                                                        Eugenix::FileSystemVersion);
        files.Mount(Eugenix::AssetsMount,
                    Eugenix::SDLPlatform::GetApplicationDataDirectory() / "Assets");
        systems.Register<Eugenix::IPlatform, Eugenix::SDLPlatform>(
            Eugenix::WindowDesc{.flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN});
        systems.Register<Eugenix::IAudioSystem, Eugenix::SDLAudioSystem>();
        systems.DependsOn<Eugenix::IAudioSystem, Eugenix::IPlatform, Eugenix::IFileSystem>();
        systems.Register<Eugenix::DebugConsole, Eugenix::DebugConsole>();
        auto& tools = systems.Register<Eugenix::ImGuiTools, Eugenix::ImGuiTools>(
            gameModule.GetLevelInspection(),
            gameModule.GetLevelEditing(),
            gameModule.GetLevelIoStructureEditing(),
            gameModule.GetLevelEntityEditing(),
            gameModule.GetLevelEntityRenaming(),
            gameModule.GetLevelEntityDuplication(),
            gameModule.GetLevelEditHistory());
        tools.SetLevelViewport(gameModule.GetLevelViewport());
        tools.SetEntityClasses(gameModule.GetLevelEntityClasses());
        tools.SetOutputEditor(gameModule.GetLevelOutputEditing());
        tools.SetParameterizedIo(gameModule.GetParameterizedIo());
        systems.Register<Eugenix::IInputSystem, Eugenix::SDLInputSystem>();
        systems.Register<Eugenix::IRenderer, Eugenix::VulkanRenderer>();
        gameModule.RegisterScene(systems, options);
        systems.DependsOn<Eugenix::ImGuiTools, Eugenix::IPlatform, Eugenix::IScene>();
        systems.UsesIfPresent<Eugenix::ImGuiTools, Eugenix::DebugConsole>();
        systems.DependsOn<Eugenix::IInputSystem, Eugenix::IPlatform>();
        systems.UsesIfPresent<Eugenix::IInputSystem, Eugenix::ImGuiTools>();
        systems.DependsOn<Eugenix::IRenderer, Eugenix::IPlatform, Eugenix::IScene>();
        systems.UsesIfPresent<Eugenix::IRenderer,
                              Eugenix::IInputSystem,
                              Eugenix::DebugConsole,
                              Eugenix::ImGuiTools>();
        return app.Run();
    }
    catch (const std::exception& error)
    {
        Eugenix::Log(Eugenix::LogLevel::Error, "Engine", error.what());
        return 1;
    }
}
