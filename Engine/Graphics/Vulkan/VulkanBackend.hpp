#pragma once
#include "Graphics/RHI/RHI.hpp"
#include <memory>
struct SDL_Window;
namespace Eugenix::Vulkan
{
    // The device owns its swapchain. Destroy both after WaitIdle and before the window.
    struct Context
    {
        std::unique_ptr<RHI::Device> device;
        RHI::Swapchain* swapchain = nullptr;
    };
    Context CreateContext(SDL_Window* window);
} // namespace Eugenix::Vulkan
