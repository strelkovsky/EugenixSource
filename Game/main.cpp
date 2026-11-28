#include "Core/Application.hpp"
#include "Graphics/Vulkan/VulkanRenderer.hpp"
#include "Platform/SDLPlatform.hpp"
#include <exception>
#include <iostream>
int main()
{
    try
    {
        Eugenix::Application app;
        auto& systems = app.GetSystems();
        systems.Register<Eugenix::IPlatform, Eugenix::SDLPlatform>(
            Eugenix::WindowDesc{.flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN});
        systems.Register<Eugenix::IRenderer, Eugenix::VulkanRenderer>();
        return app.Run();
    }
    catch (const std::exception& error)
    {
        std::cerr << "Fatal error: " << error.what() << '\n';
        return 1;
    }
}
