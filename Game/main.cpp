#include "Core/Application.hpp"
#include "Graphics/Vulkan/VulkanRenderer.hpp"
#include "Platform/SDLPlatform.hpp"
#include <exception>
#include <filesystem>
#include <iostream>
int main(int argc, char** argv)
{
    try
    {
        if (argc > 7)
        {
            std::cerr << "Usage: Eugenix [texture-file [normal-map-file [specular-map-file "
                         "[roughness-map-file [metallic-map-file [ao-map-file]]]]]]\n";
            return 1;
        }

        Eugenix::Application app;
        auto& systems = app.GetSystems();
        systems.Register<Eugenix::IPlatform, Eugenix::SDLPlatform>(
            Eugenix::WindowDesc{.flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN});
        systems.Register<Eugenix::IRenderer, Eugenix::VulkanRenderer>(
            argc >= 2 ? std::filesystem::path(argv[1]) : std::filesystem::path{},
            argc >= 3 ? std::filesystem::path(argv[2]) : std::filesystem::path{},
            argc >= 4 ? std::filesystem::path(argv[3]) : std::filesystem::path{},
            argc >= 5 ? std::filesystem::path(argv[4]) : std::filesystem::path{},
            argc >= 6 ? std::filesystem::path(argv[5]) : std::filesystem::path{},
            argc == 7 ? std::filesystem::path(argv[6]) : std::filesystem::path{});
        return app.Run();
    }
    catch (const std::exception& error)
    {
        std::cerr << "Fatal error: " << error.what() << '\n';
        return 1;
    }
}
