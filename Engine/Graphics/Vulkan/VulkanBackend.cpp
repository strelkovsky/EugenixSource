#include "VulkanBackend.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <vulkan/vulkan.h>
#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace Eugenix::Vulkan
{
    namespace
    {
        void Check(VkResult result, const char* operation)
        {
            if (result != VK_SUCCESS)
                throw std::runtime_error(std::string(operation) + " failed (VkResult " +
                                         std::to_string(result) + ")");
        }

        class VulkanTexture final : public RHI::Texture
        {
        public:
            RHI::TextureDesc desc;
            VkImage image = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
            const RHI::TextureDesc& GetDesc() const noexcept override
            {
                return desc;
            }
        };

        class VulkanShader final : public RHI::Shader
        {
        public:
            VulkanShader(VkDevice device, VkShaderModule module, RHI::ShaderStage stage)
                : device(device), module(module), stage(stage)
            {
            }

            ~VulkanShader() override
            {
                vkDestroyShaderModule(device, module, nullptr);
            }

            RHI::ShaderStage GetStage() const noexcept override
            {
                return stage;
            }

            VkDevice device;
            VkShaderModule module;
            RHI::ShaderStage stage;
        };

        class VulkanPipeline final : public RHI::GraphicsPipeline
        {
        public:
            explicit VulkanPipeline(VkDevice device) : device(device)
            {
            }

            ~VulkanPipeline() override
            {
                if (pipeline)
                    vkDestroyPipeline(device, pipeline, nullptr);
                if (layout)
                    vkDestroyPipelineLayout(device, layout, nullptr);
            }

            VkDevice device;
            VkPipeline pipeline = VK_NULL_HANDLE;
            VkPipelineLayout layout = VK_NULL_HANDLE;
            RHI::Format colorFormat = RHI::Format::Undefined;
        };

        class VulkanCommandList final : public RHI::CommandList
        {
        public:
            VkCommandBuffer buffer = VK_NULL_HANDLE;
            VkDevice device = VK_NULL_HANDLE;
            bool rendering = false;
            bool pipelineBound = false;
            bool viewportSet = false;
            RHI::Format attachmentFormat = RHI::Format::Undefined;

            void Barrier(const RHI::TextureBarrier& b) override
            {
                auto* texture = dynamic_cast<VulkanTexture*>(b.texture);
                if (!texture)
                    throw std::runtime_error("Invalid Vulkan texture barrier");
                VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
                barrier.image = texture->image;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                if (b.before == RHI::ResourceState::Undefined &&
                    b.after == RHI::ResourceState::RenderTarget)
                {
                    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                    barrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    barrier.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
                    barrier.dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
                    barrier.dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
                }

                else if (b.before == RHI::ResourceState::RenderTarget &&
                         b.after == RHI::ResourceState::Present)
                {
                    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    barrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
                    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
                    barrier.srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
                    barrier.dstStageMask = VK_PIPELINE_STAGE_2_NONE;
                }
                else
                    throw std::runtime_error("Unsupported Vulkan texture transition");
                VkDependencyInfo info{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                info.imageMemoryBarrierCount = 1;
                info.pImageMemoryBarriers = &barrier;
                vkCmdPipelineBarrier2(buffer, &info);
            }

            void Barrier(const RHI::BufferBarrier&) override
            {
                throw std::runtime_error("Vulkan buffer barriers are not implemented");
            }

            void BeginRendering(RHI::Texture& target, RHI::ClearColor color) override
            {
                auto* texture = dynamic_cast<VulkanTexture*>(&target);
                if (!texture || rendering)
                    throw std::runtime_error("Invalid Vulkan color attachment or rendering state");
                VkRenderingAttachmentInfo attachment{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
                attachment.imageView = texture->view;
                attachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                attachment.clearValue.color = {{color.r, color.g, color.b, color.a}};
                VkRenderingInfo info{VK_STRUCTURE_TYPE_RENDERING_INFO};
                info.renderArea.extent = {texture->desc.extent.width, texture->desc.extent.height};
                info.layerCount = 1;
                info.colorAttachmentCount = 1;
                info.pColorAttachments = &attachment;
                vkCmdBeginRendering(buffer, &info);
                attachmentFormat = texture->desc.format;
                pipelineBound = false;
                viewportSet = false;
                rendering = true;
            }

            void EndRendering() override
            {
                if (!rendering)
                    throw std::logic_error("Rendering has not begun");
                vkCmdEndRendering(buffer);
                rendering = false;
            }

            void SetViewportAndScissor(RHI::Extent2D extent) override
            {
                if (!rendering || !extent.width || !extent.height)
                    throw std::logic_error("Invalid viewport or rendering state");
                VkViewport viewport{0.0f,
                                    0.0f,
                                    static_cast<float>(extent.width),
                                    static_cast<float>(extent.height),
                                    0.0f,
                                    1.0f};
                VkRect2D scissor{{0, 0}, {extent.width, extent.height}};
                vkCmdSetViewport(buffer, 0, 1, &viewport);
                vkCmdSetScissor(buffer, 0, 1, &scissor);
                viewportSet = true;
            }

            void BindPipeline(RHI::GraphicsPipeline& source) override
            {
                auto* pipeline = dynamic_cast<VulkanPipeline*>(&source);
                if (!rendering || !pipeline || pipeline->device != device ||
                    pipeline->colorFormat != attachmentFormat)
                    throw std::logic_error("Incompatible Vulkan graphics pipeline");
                vkCmdBindPipeline(buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->pipeline);
                pipelineBound = true;
            }

            void Draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override
            {
                if (!rendering || !pipelineBound || !viewportSet || vertexCount == 0)
                    throw std::logic_error(
                        "Draw requires rendering, a pipeline, a viewport and vertices");
                vkCmdDraw(buffer, vertexCount, 1, firstVertex, 0);
            }
        };

        class VulkanSwapchain final : public RHI::Swapchain
        {
        public:
            VkSwapchainKHR handle = VK_NULL_HANDLE;
            VkExtent2D extent{};
            VkFormat format = VK_FORMAT_UNDEFINED;
            std::vector<std::unique_ptr<VulkanTexture>> images;
            std::vector<VkSemaphore> renderFinished;
            RHI::Extent2D GetExtent() const noexcept override
            {
                return {extent.width, extent.height};
            }
        };

        struct Frame
        {
            VkCommandPool pool = VK_NULL_HANDLE;
            VkCommandBuffer buffer = VK_NULL_HANDLE;
            VkSemaphore imageAvailable = VK_NULL_HANDLE;
            VkFence fence = VK_NULL_HANDLE;
            VulkanCommandList commands;
        };

        class VulkanDevice final : public RHI::Device
        {
        public:
            ~VulkanDevice() override
            {
                Cleanup();
            }

            void Initialize(SDL_Window* window);
            RHI::Backend GetBackend() const noexcept override
            {
                return RHI::Backend::Vulkan;
            }

            std::unique_ptr<RHI::Buffer> CreateBuffer(const RHI::BufferDesc&) override
            {
                throw std::runtime_error("Vulkan buffers are not implemented");
            }

            std::unique_ptr<RHI::Texture> CreateTexture(const RHI::TextureDesc&) override
            {
                throw std::runtime_error("Vulkan textures are not implemented");
            }

            std::unique_ptr<RHI::Shader> CreateShader(const RHI::ShaderDesc& desc) override;
            std::unique_ptr<RHI::GraphicsPipeline>
            CreateGraphicsPipeline(const RHI::GraphicsPipelineDesc& desc) override;

            RHI::FrameContext* BeginFrame(RHI::Swapchain& swapchain) override;
            void EndFrame(RHI::Swapchain& swapchain, RHI::FrameContext& frame) override;
            void WaitIdle() override
            {
                if (device_)
                    Check(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle");
            }
            VulkanSwapchain swapchain_;

        private:
            void Cleanup() noexcept;
            void DestroySwapchain() noexcept;
            bool RecreateSwapchain();
            SDL_Window* window_ = nullptr;
            VkInstance instance_ = VK_NULL_HANDLE;
            VkSurfaceKHR surface_ = VK_NULL_HANDLE;
            VkPhysicalDevice physical_ = VK_NULL_HANDLE;
            VkDevice device_ = VK_NULL_HANDLE;
            VkQueue queue_ = VK_NULL_HANDLE;
            uint32_t queueFamily_ = 0;
            std::array<Frame, 2> frames_{};
            uint32_t currentFrame_ = 0;
            uint32_t imageIndex_ = 0;
            uint64_t frameNumber_ = 0;
            bool needsRecreate_ = true;
            bool frameActive_ = false;
            RHI::FrameContext frameContext_{};
        };

        void VulkanDevice::Initialize(SDL_Window* window)
        {
            window_ = window;
            Uint32 count = 0;
            const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&count);
            if (!extensions)
                throw std::runtime_error(std::string("SDL Vulkan extensions: ") + SDL_GetError());
            VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
            app.pApplicationName = "Eugenix";
            app.applicationVersion = VK_MAKE_VERSION(0, 1, 0);
            app.pEngineName = "Eugenix";
            app.apiVersion = VK_API_VERSION_1_3;
            VkInstanceCreateInfo instanceInfo{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
            instanceInfo.pApplicationInfo = &app;
            instanceInfo.enabledExtensionCount = count;
            instanceInfo.ppEnabledExtensionNames = extensions;
            Check(vkCreateInstance(&instanceInfo, nullptr, &instance_), "vkCreateInstance");
            if (!SDL_Vulkan_CreateSurface(window_, instance_, nullptr, &surface_))
                throw std::runtime_error(std::string("SDL Vulkan surface: ") + SDL_GetError());
            uint32_t physicalCount = 0;
            Check(vkEnumeratePhysicalDevices(instance_, &physicalCount, nullptr),
                  "vkEnumeratePhysicalDevices");
            std::vector<VkPhysicalDevice> devices(physicalCount);
            Check(vkEnumeratePhysicalDevices(instance_, &physicalCount, devices.data()),
                  "vkEnumeratePhysicalDevices");
            for (auto candidate : devices)
            {
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(candidate, &props);
                if (props.apiVersion < VK_API_VERSION_1_3)
                    continue;
                VkPhysicalDeviceVulkan13Features f13{
                    VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
                VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
                features.pNext = &f13;
                vkGetPhysicalDeviceFeatures2(candidate, &features);
                if (!f13.dynamicRendering || !f13.synchronization2)
                    continue;
                uint32_t extensionCount = 0;
                Check(vkEnumerateDeviceExtensionProperties(
                          candidate, nullptr, &extensionCount, nullptr),
                      "vkEnumerateDeviceExtensionProperties");
                std::vector<VkExtensionProperties> available(extensionCount);
                Check(vkEnumerateDeviceExtensionProperties(
                          candidate, nullptr, &extensionCount, available.data()),
                      "vkEnumerateDeviceExtensionProperties");
                if (std::none_of(available.begin(),
                                 available.end(),
                                 [](const auto& e)
                                 {
                                     return std::string(e.extensionName) ==
                                            VK_KHR_SWAPCHAIN_EXTENSION_NAME;
                                 }))
                    continue;
                uint32_t queueCount = 0;
                vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueCount, nullptr);
                std::vector<VkQueueFamilyProperties> families(queueCount);
                vkGetPhysicalDeviceQueueFamilyProperties(candidate, &queueCount, families.data());
                for (uint32_t i = 0; i < queueCount; ++i)
                {
                    VkBool32 present = VK_FALSE;
                    Check(vkGetPhysicalDeviceSurfaceSupportKHR(candidate, i, surface_, &present),
                          "vkGetPhysicalDeviceSurfaceSupportKHR");
                    if ((families[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present)
                    {
                        physical_ = candidate;
                        queueFamily_ = i;
                        break;
                    }
                }
                if (physical_)
                    break;
            }
            if (!physical_)
                throw std::runtime_error("No Vulkan 1.3 device with graphics, presentation, "
                                         "dynamic rendering and synchronization2");
            float priority = 1.0f;
            VkDeviceQueueCreateInfo queueInfo{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
            queueInfo.queueFamilyIndex = queueFamily_;
            queueInfo.queueCount = 1;
            queueInfo.pQueuePriorities = &priority;
            VkPhysicalDeviceVulkan13Features features{
                VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES};
            features.dynamicRendering = VK_TRUE;
            features.synchronization2 = VK_TRUE;
            const char* deviceExtensions[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
            VkDeviceCreateInfo deviceInfo{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
            deviceInfo.pNext = &features;
            deviceInfo.queueCreateInfoCount = 1;
            deviceInfo.pQueueCreateInfos = &queueInfo;
            deviceInfo.enabledExtensionCount = 1;
            deviceInfo.ppEnabledExtensionNames = deviceExtensions;
            Check(vkCreateDevice(physical_, &deviceInfo, nullptr, &device_), "vkCreateDevice");
            vkGetDeviceQueue(device_, queueFamily_, 0, &queue_);
            for (auto& frame : frames_)
            {
                VkCommandPoolCreateInfo pool{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
                pool.queueFamilyIndex = queueFamily_;
                Check(vkCreateCommandPool(device_, &pool, nullptr, &frame.pool),
                      "vkCreateCommandPool");
                VkCommandBufferAllocateInfo allocate{
                    VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
                allocate.commandPool = frame.pool;
                allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
                allocate.commandBufferCount = 1;
                Check(vkAllocateCommandBuffers(device_, &allocate, &frame.buffer),
                      "vkAllocateCommandBuffers");
                frame.commands.buffer = frame.buffer;
                frame.commands.device = device_;
                VkSemaphoreCreateInfo semaphore{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
                Check(vkCreateSemaphore(device_, &semaphore, nullptr, &frame.imageAvailable),
                      "vkCreateSemaphore");
                VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
                fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
                Check(vkCreateFence(device_, &fence, nullptr, &frame.fence), "vkCreateFence");
            }
        }
        std::unique_ptr<RHI::Shader> VulkanDevice::CreateShader(const RHI::ShaderDesc& desc)
        {
            if (desc.bytecode.empty() || desc.bytecode.front() != 0x07230203)
                throw std::invalid_argument("Shader must contain SPIR-V bytecode");
            VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
            info.codeSize = desc.bytecode.size_bytes();
            info.pCode = desc.bytecode.data();
            VkShaderModule module = VK_NULL_HANDLE;
            Check(vkCreateShaderModule(device_, &info, nullptr, &module), "vkCreateShaderModule");
            try
            {
                return std::make_unique<VulkanShader>(device_, module, desc.stage);
            }
            catch (...)
            {
                vkDestroyShaderModule(device_, module, nullptr);
                throw;
            }
        }

        std::unique_ptr<RHI::GraphicsPipeline>
        VulkanDevice::CreateGraphicsPipeline(const RHI::GraphicsPipelineDesc& desc)
        {
            auto* vertex = dynamic_cast<VulkanShader*>(desc.vertexShader);
            auto* fragment = dynamic_cast<VulkanShader*>(desc.fragmentShader);
            if (!vertex || !fragment || vertex->device != device_ || fragment->device != device_ ||
                vertex->stage != RHI::ShaderStage::Vertex ||
                fragment->stage != RHI::ShaderStage::Fragment)
                throw std::invalid_argument(
                    "Pipeline requires Vulkan vertex and fragment shaders from this device");
            VkFormat colorFormat = VK_FORMAT_UNDEFINED;
            switch (desc.colorFormat)
            {
            case RHI::Format::RGBA8_UNorm:
                colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
                break;
            case RHI::Format::RGBA8_SRGB:
                colorFormat = VK_FORMAT_R8G8B8A8_SRGB;
                break;
            case RHI::Format::BGRA8_UNorm:
                colorFormat = VK_FORMAT_B8G8R8A8_UNORM;
                break;
            case RHI::Format::BGRA8_SRGB:
                colorFormat = VK_FORMAT_B8G8R8A8_SRGB;
                break;
            default:
                throw std::invalid_argument("Unsupported pipeline color format");
            }
            auto pipeline = std::make_unique<VulkanPipeline>(device_);
            pipeline->colorFormat = desc.colorFormat;
            VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            Check(vkCreatePipelineLayout(device_, &layout, nullptr, &pipeline->layout),
                  "vkCreatePipelineLayout");
            VkPipelineShaderStageCreateInfo stages[2]{};
            stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
            stages[0].module = vertex->module;
            stages[0].pName = "main";
            stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
            stages[1].module = fragment->module;
            stages[1].pName = "main";
            VkPipelineVertexInputStateCreateInfo vertexInput{
                VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo assembly{
                VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
            assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
            VkPipelineViewportStateCreateInfo viewport{
                VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
            viewport.viewportCount = 1;
            viewport.scissorCount = 1;
            VkPipelineRasterizationStateCreateInfo raster{
                VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
            raster.polygonMode = VK_POLYGON_MODE_FILL;
            raster.cullMode = VK_CULL_MODE_NONE;
            raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
            raster.lineWidth = 1.0f;
            VkPipelineMultisampleStateCreateInfo multisample{
                VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
            multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
            VkPipelineColorBlendAttachmentState color{};
            color.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                   VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
            VkPipelineColorBlendStateCreateInfo blend{
                VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
            blend.attachmentCount = 1;
            blend.pAttachments = &color;
            const VkDynamicState dynamicStates[] = {VK_DYNAMIC_STATE_VIEWPORT,
                                                    VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{
                VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
            dynamic.dynamicStateCount = 2;
            dynamic.pDynamicStates = dynamicStates;
            VkPipelineRenderingCreateInfo rendering{
                VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};
            rendering.colorAttachmentCount = 1;
            rendering.pColorAttachmentFormats = &colorFormat;
            VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
            info.pNext = &rendering;
            info.stageCount = 2;
            info.pStages = stages;
            info.pVertexInputState = &vertexInput;
            info.pInputAssemblyState = &assembly;
            info.pViewportState = &viewport;
            info.pRasterizationState = &raster;
            info.pMultisampleState = &multisample;
            info.pColorBlendState = &blend;
            info.pDynamicState = &dynamic;
            info.layout = pipeline->layout;
            Check(vkCreateGraphicsPipelines(
                      device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline->pipeline),
                  "vkCreateGraphicsPipelines");
            return pipeline;
        }

        void VulkanDevice::DestroySwapchain() noexcept
        {
            if (!device_)
                return;
            for (auto semaphore : swapchain_.renderFinished)
                vkDestroySemaphore(device_, semaphore, nullptr);
            swapchain_.renderFinished.clear();
            for (auto& image : swapchain_.images)
                if (image->view)
                    vkDestroyImageView(device_, image->view, nullptr);
            swapchain_.images.clear();
            if (swapchain_.handle)
                vkDestroySwapchainKHR(device_, swapchain_.handle, nullptr);
            swapchain_.handle = VK_NULL_HANDLE;
        }
        void VulkanDevice::Cleanup() noexcept
        {
            if (device_)
                vkDeviceWaitIdle(device_);
            DestroySwapchain();
            if (device_)
            {
                for (auto& frame : frames_)
                {
                    if (frame.fence)
                        vkDestroyFence(device_, frame.fence, nullptr);
                    if (frame.imageAvailable)
                        vkDestroySemaphore(device_, frame.imageAvailable, nullptr);
                    if (frame.pool)
                        vkDestroyCommandPool(device_, frame.pool, nullptr);
                }
                vkDestroyDevice(device_, nullptr);
            }
            if (surface_)
                SDL_Vulkan_DestroySurface(instance_, surface_, nullptr);
            if (instance_)
                vkDestroyInstance(instance_, nullptr);
        }
        bool VulkanDevice::RecreateSwapchain()
        {
            int width = 0, height = 0;
            if (!SDL_GetWindowSizeInPixels(window_, &width, &height))
                throw std::runtime_error(SDL_GetError());
            if (width <= 0 || height <= 0)
                return false;
            Check(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle");
            DestroySwapchain();
            VkSurfaceCapabilitiesKHR caps{};
            Check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps),
                  "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
            uint32_t count = 0;
            Check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, nullptr),
                  "vkGetPhysicalDeviceSurfaceFormatsKHR");
            if (!count)
                throw std::runtime_error("No Vulkan surface formats");
            std::vector<VkSurfaceFormatKHR> formats(count);
            Check(vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, formats.data()),
                  "vkGetPhysicalDeviceSurfaceFormatsKHR");
            auto format = formats.front();
            for (const auto& candidate : formats)
            {
                if (candidate.format == VK_FORMAT_B8G8R8A8_SRGB ||
                    candidate.format == VK_FORMAT_R8G8B8A8_SRGB ||
                    candidate.format == VK_FORMAT_B8G8R8A8_UNORM ||
                    candidate.format == VK_FORMAT_R8G8B8A8_UNORM)
                {
                    format = candidate;
                    if (candidate.format == VK_FORMAT_B8G8R8A8_SRGB &&
                        candidate.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR)
                        break;
                }
            }
            if (format.format != VK_FORMAT_B8G8R8A8_SRGB &&
                format.format != VK_FORMAT_R8G8B8A8_SRGB &&
                format.format != VK_FORMAT_B8G8R8A8_UNORM &&
                format.format != VK_FORMAT_R8G8B8A8_UNORM)
                throw std::runtime_error("No supported RGBA/BGRA Vulkan surface format");
            if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT))
                throw std::runtime_error("Surface does not support color attachments");
            VkExtent2D extent = caps.currentExtent;
            if (extent.width == std::numeric_limits<uint32_t>::max())
            {
                extent.width = std::clamp(static_cast<uint32_t>(width),
                                          caps.minImageExtent.width,
                                          caps.maxImageExtent.width);
                extent.height = std::clamp(static_cast<uint32_t>(height),
                                           caps.minImageExtent.height,
                                           caps.maxImageExtent.height);
            }
            if (!extent.width || !extent.height)
                return false;
            uint32_t imageCount = caps.minImageCount + 1;
            if (caps.maxImageCount && imageCount > caps.maxImageCount)
                imageCount = caps.maxImageCount;
            VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
            for (auto choice : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
                                VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                                VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
                                VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR})
                if (caps.supportedCompositeAlpha & choice)
                {
                    alpha = choice;
                    break;
                }
            VkSwapchainCreateInfoKHR info{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
            info.surface = surface_;
            info.minImageCount = imageCount;
            info.imageFormat = format.format;
            info.imageColorSpace = format.colorSpace;
            info.imageExtent = extent;
            info.imageArrayLayers = 1;
            info.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.preTransform = caps.currentTransform;
            info.compositeAlpha = alpha;
            info.presentMode = VK_PRESENT_MODE_FIFO_KHR;
            info.clipped = VK_TRUE;
            Check(vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain_.handle),
                  "vkCreateSwapchainKHR");
            swapchain_.extent = extent;
            swapchain_.format = format.format;
            Check(vkGetSwapchainImagesKHR(device_, swapchain_.handle, &imageCount, nullptr),
                  "vkGetSwapchainImagesKHR");
            std::vector<VkImage> images(imageCount);
            Check(vkGetSwapchainImagesKHR(device_, swapchain_.handle, &imageCount, images.data()),
                  "vkGetSwapchainImagesKHR");
            for (auto image : images)
            {
                auto texture = std::make_unique<VulkanTexture>();
                texture->image = image;
                texture->desc.extent = {extent.width, extent.height};
                switch (format.format)
                {
                case VK_FORMAT_B8G8R8A8_SRGB:
                    texture->desc.format = RHI::Format::BGRA8_SRGB;
                    break;
                case VK_FORMAT_R8G8B8A8_SRGB:
                    texture->desc.format = RHI::Format::RGBA8_SRGB;
                    break;
                case VK_FORMAT_B8G8R8A8_UNORM:
                    texture->desc.format = RHI::Format::BGRA8_UNorm;
                    break;
                default:
                    texture->desc.format = RHI::Format::RGBA8_UNorm;
                    break;
                }
                VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
                view.image = image;
                view.viewType = VK_IMAGE_VIEW_TYPE_2D;
                view.format = format.format;
                view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                Check(vkCreateImageView(device_, &view, nullptr, &texture->view),
                      "vkCreateImageView");
                swapchain_.images.push_back(std::move(texture));
                VkSemaphore semaphore = VK_NULL_HANDLE;
                VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
                Check(vkCreateSemaphore(device_, &semInfo, nullptr, &semaphore),
                      "vkCreateSemaphore");
                swapchain_.renderFinished.push_back(semaphore);
            }
            needsRecreate_ = false;
            return true;
        }
        RHI::FrameContext* VulkanDevice::BeginFrame(RHI::Swapchain& swapchain)
        {
            if (&swapchain != &swapchain_ || frameActive_)
                throw std::logic_error("Invalid Vulkan frame");
            int width = 0, height = 0;
            if (!SDL_GetWindowSizeInPixels(window_, &width, &height))
                throw std::runtime_error(SDL_GetError());
            if (width <= 0 || height <= 0 || (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED))
                return nullptr;
            if (static_cast<uint32_t>(width) != swapchain_.extent.width ||
                static_cast<uint32_t>(height) != swapchain_.extent.height)
                needsRecreate_ = true;
            if (needsRecreate_ && !RecreateSwapchain())
                return nullptr;
            auto& frame = frames_[currentFrame_];
            Check(vkWaitForFences(device_, 1, &frame.fence, VK_TRUE, UINT64_MAX),
                  "vkWaitForFences");
            auto result = vkAcquireNextImageKHR(device_,
                                                swapchain_.handle,
                                                UINT64_MAX,
                                                frame.imageAvailable,
                                                VK_NULL_HANDLE,
                                                &imageIndex_);
            if (result == VK_ERROR_OUT_OF_DATE_KHR)
            {
                needsRecreate_ = true;
                return nullptr;
            }
            if (result == VK_SUBOPTIMAL_KHR)
                needsRecreate_ = true;
            else
                Check(result, "vkAcquireNextImageKHR");
            Check(vkResetCommandPool(device_, frame.pool, 0), "vkResetCommandPool");
            VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            Check(vkBeginCommandBuffer(frame.buffer, &begin), "vkBeginCommandBuffer");
            frameContext_ = {
                currentFrame_, frameNumber_, &frame.commands, swapchain_.images[imageIndex_].get()};
            frameActive_ = true;
            return &frameContext_;
        }
        void VulkanDevice::EndFrame(RHI::Swapchain& swapchain, RHI::FrameContext& context)
        {
            if (&swapchain != &swapchain_ || &context != &frameContext_ || !frameActive_)
                throw std::logic_error("Invalid Vulkan frame");
            auto& frame = frames_[currentFrame_];
            if (frame.commands.rendering)
                throw std::logic_error("Rendering must end before the frame");
            Check(vkEndCommandBuffer(frame.buffer), "vkEndCommandBuffer");
            VkSemaphoreSubmitInfo wait{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
            wait.semaphore = frame.imageAvailable;
            wait.stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
            VkSemaphoreSubmitInfo signal{VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO};
            signal.semaphore = swapchain_.renderFinished[imageIndex_];
            signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
            VkCommandBufferSubmitInfo command{VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO};
            command.commandBuffer = frame.buffer;
            VkSubmitInfo2 submit{VK_STRUCTURE_TYPE_SUBMIT_INFO_2};
            submit.waitSemaphoreInfoCount = 1;
            submit.pWaitSemaphoreInfos = &wait;
            submit.commandBufferInfoCount = 1;
            submit.pCommandBufferInfos = &command;
            submit.signalSemaphoreInfoCount = 1;
            submit.pSignalSemaphoreInfos = &signal;
            Check(vkResetFences(device_, 1, &frame.fence), "vkResetFences");
            Check(vkQueueSubmit2(queue_, 1, &submit, frame.fence), "vkQueueSubmit2");
            VkPresentInfoKHR present{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &swapchain_.renderFinished[imageIndex_];
            present.swapchainCount = 1;
            present.pSwapchains = &swapchain_.handle;
            present.pImageIndices = &imageIndex_;
            auto result = vkQueuePresentKHR(queue_, &present);
            frameActive_ = false;
            currentFrame_ = (currentFrame_ + 1) % static_cast<uint32_t>(frames_.size());
            ++frameNumber_;
            if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR)
                needsRecreate_ = true;
            else
                Check(result, "vkQueuePresentKHR");
        }
    } // namespace
    Context CreateContext(SDL_Window* window)
    {
        if (!window)
            throw std::invalid_argument("Vulkan window is null");
        auto device = std::make_unique<VulkanDevice>();
        device->Initialize(window);
        auto* swapchain = &device->swapchain_;
        return {std::move(device), swapchain};
    }
} // namespace Eugenix::Vulkan
