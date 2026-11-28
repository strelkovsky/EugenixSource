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
#include <utility>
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

        struct VulkanBufferStorage
        {
            explicit VulkanBufferStorage(VkDevice device) : device(device)
            {
            }

            ~VulkanBufferStorage()
            {
                if (mapped)
                    vkUnmapMemory(device, memory);
                if (handle)
                    vkDestroyBuffer(device, handle, nullptr);
                if (memory)
                    vkFreeMemory(device, memory, nullptr);
            }

            VkDevice device;
            VkBuffer handle = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            bool mapped = false;
        };

        class VulkanBuffer final : public RHI::Buffer
        {
        public:
            explicit VulkanBuffer(VkDevice device, const RHI::BufferDesc& desc)
                : device(device), storage(std::make_shared<VulkanBufferStorage>(device)),
                  desc_(desc)
            {
            }

            void Initialize(VkPhysicalDevice physical);

            const RHI::BufferDesc& GetDesc() const noexcept override
            {
                return desc_;
            }

            void* Map() override
            {
                if (desc_.memory == RHI::MemoryUsage::GPUOnly || storage->mapped)
                    throw std::logic_error("Buffer cannot be mapped or is already mapped");
                void* data = nullptr;
                Check(vkMapMemory(device, storage->memory, 0, VK_WHOLE_SIZE, 0, &data),
                      "vkMapMemory");
                storage->mapped = true;
                return data;
            }

            void Unmap() override
            {
                if (!storage->mapped)
                    throw std::logic_error("Buffer is not mapped");
                vkUnmapMemory(device, storage->memory);
                storage->mapped = false;
            }

            void Flush(std::uint64_t offset, std::uint64_t size) override
            {
                const auto range = MappedRange(offset, size);
                Check(vkFlushMappedMemoryRanges(device, 1, &range), "vkFlushMappedMemoryRanges");
            }

            void Invalidate(std::uint64_t offset, std::uint64_t size) override
            {
                const auto range = MappedRange(offset, size);
                Check(vkInvalidateMappedMemoryRanges(device, 1, &range),
                      "vkInvalidateMappedMemoryRanges");
            }

            VkDevice device;
            std::shared_ptr<VulkanBufferStorage> storage;

        private:
            VkMappedMemoryRange MappedRange(std::uint64_t offset, std::uint64_t size) const
            {
                if (!storage->mapped || size == 0 || offset > desc_.size ||
                    size > desc_.size - offset)
                    throw std::out_of_range("Buffer range must be mapped, non-empty and in bounds");
                const VkDeviceSize start = offset - offset % atomSize_;
                const VkDeviceSize end = offset + size;
                const VkDeviceSize remainder = end % atomSize_;
                const VkDeviceSize padding = remainder ? atomSize_ - remainder : 0;
                const VkDeviceSize alignedEnd = end + std::min(padding, allocationSize_ - end);
                VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
                range.memory = storage->memory;
                range.offset = start;
                range.size = alignedEnd == allocationSize_ ? VK_WHOLE_SIZE : alignedEnd - start;
                return range;
            }

            RHI::BufferDesc desc_;
            VkDeviceSize allocationSize_ = 0;
            VkDeviceSize atomSize_ = 1;
        };

        void VulkanBuffer::Initialize(VkPhysicalDevice physical)
        {
            const auto flags = static_cast<std::uint32_t>(desc_.usage);
            constexpr auto known = static_cast<std::uint32_t>(RHI::BufferUsage::Vertex) |
                                   static_cast<std::uint32_t>(RHI::BufferUsage::Index) |
                                   static_cast<std::uint32_t>(RHI::BufferUsage::Uniform) |
                                   static_cast<std::uint32_t>(RHI::BufferUsage::Storage) |
                                   static_cast<std::uint32_t>(RHI::BufferUsage::TransferSrc) |
                                   static_cast<std::uint32_t>(RHI::BufferUsage::TransferDst);
            if (desc_.size == 0 || flags == 0 || (flags & ~known))
                throw std::invalid_argument("Invalid buffer size or usage");
            VkBufferUsageFlags usage = 0;
            if (flags & static_cast<std::uint32_t>(RHI::BufferUsage::Vertex))
                usage |= VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
            if (flags & static_cast<std::uint32_t>(RHI::BufferUsage::Index))
                usage |= VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
            if (flags & static_cast<std::uint32_t>(RHI::BufferUsage::Uniform))
                usage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
            if (flags & static_cast<std::uint32_t>(RHI::BufferUsage::Storage))
                usage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
            if (flags & static_cast<std::uint32_t>(RHI::BufferUsage::TransferSrc))
                usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            if (flags & static_cast<std::uint32_t>(RHI::BufferUsage::TransferDst))
                usage |= VK_BUFFER_USAGE_TRANSFER_DST_BIT;
            VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
            info.size = desc_.size;
            info.usage = usage;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            Check(vkCreateBuffer(device, &info, nullptr, &storage->handle), "vkCreateBuffer");
            VkMemoryRequirements requirements{};
            vkGetBufferMemoryRequirements(device, storage->handle, &requirements);
            VkPhysicalDeviceMemoryProperties properties{};
            vkGetPhysicalDeviceMemoryProperties(physical, &properties);
            VkPhysicalDeviceProperties deviceProperties{};
            vkGetPhysicalDeviceProperties(physical, &deviceProperties);
            atomSize_ = deviceProperties.limits.nonCoherentAtomSize;
            const bool hostVisible = desc_.memory != RHI::MemoryUsage::GPUOnly;
            std::uint32_t index = UINT32_MAX;
            int bestScore = -1;
            for (std::uint32_t i = 0; i < properties.memoryTypeCount; ++i)
            {
                const auto type = properties.memoryTypes[i].propertyFlags;
                if (!(requirements.memoryTypeBits & (1u << i)) ||
                    (hostVisible && !(type & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)) ||
                    (!hostVisible && !(type & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)))
                    continue;
                int score = 0;
                if (hostVisible && (type & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
                    score += 2;
                if (desc_.memory == RHI::MemoryUsage::GPUToCPU &&
                    (type & VK_MEMORY_PROPERTY_HOST_CACHED_BIT))
                    score += 1;
                if (!hostVisible && (type & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
                    score += 2;
                if (score > bestScore)
                {
                    bestScore = score;
                    index = i;
                }
            }
            if (index == UINT32_MAX)
                throw std::runtime_error("No compatible Vulkan buffer memory type");
            allocationSize_ = requirements.size;
            VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocation.allocationSize = allocationSize_;
            allocation.memoryTypeIndex = index;
            Check(vkAllocateMemory(device, &allocation, nullptr, &storage->memory),
                  "vkAllocateMemory");
            Check(vkBindBufferMemory(device, storage->handle, storage->memory, 0),
                  "vkBindBufferMemory");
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

        struct VulkanPipelineStorage
        {
            explicit VulkanPipelineStorage(VkDevice device) : device(device)
            {
            }

            ~VulkanPipelineStorage()
            {
                if (pipeline)
                    vkDestroyPipeline(device, pipeline, nullptr);
                if (layout)
                    vkDestroyPipelineLayout(device, layout, nullptr);
            }

            VkDevice device;
            VkPipeline pipeline = VK_NULL_HANDLE;
            VkPipelineLayout layout = VK_NULL_HANDLE;
        };

        class VulkanPipeline final : public RHI::GraphicsPipeline
        {
        public:
            explicit VulkanPipeline(VkDevice device)
                : device(device), storage(std::make_shared<VulkanPipelineStorage>(device))
            {
            }

            VkDevice device;
            std::shared_ptr<VulkanPipelineStorage> storage;
            RHI::Format colorFormat = RHI::Format::Undefined;
            std::vector<std::uint32_t> vertexBindings;
        };

        class VulkanCommandList final : public RHI::CommandList
        {
        public:
            VkCommandBuffer buffer = VK_NULL_HANDLE;
            VkDevice device = VK_NULL_HANDLE;
            std::uint32_t maxVertexBindings = 0;
            bool rendering = false;
            bool pipelineBound = false;
            bool viewportSet = false;
            bool indexBufferBound = false;
            std::uint64_t indexCapacity = 0;
            RHI::Format attachmentFormat = RHI::Format::Undefined;
            std::vector<std::uint32_t> boundBindings;
            std::vector<std::uint32_t> requiredBindings;
            // References are released only after this frame's submission fence signals.
            std::vector<std::shared_ptr<void>> retainedResources;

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
                    // Link the layout transition to the acquire semaphore wait.
                    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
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

            void Barrier(const RHI::BufferBarrier& transition) override
            {
                auto* resource = dynamic_cast<VulkanBuffer*>(transition.buffer);
                if (rendering || !resource || resource->device != device)
                    throw std::invalid_argument("Invalid buffer barrier or rendering state");
                auto state = [](RHI::ResourceState value)
                {
                    switch (value)
                    {
                    case RHI::ResourceState::Undefined:
                        return std::pair<VkPipelineStageFlags2, VkAccessFlags2>{
                            VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE};
                    case RHI::ResourceState::CopySource:
                        return std::pair<VkPipelineStageFlags2, VkAccessFlags2>{
                            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT};
                    case RHI::ResourceState::CopyDestination:
                        return std::pair<VkPipelineStageFlags2, VkAccessFlags2>{
                            VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT};
                    case RHI::ResourceState::VertexBuffer:
                        return std::pair<VkPipelineStageFlags2, VkAccessFlags2>{
                            VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
                            VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT};
                    case RHI::ResourceState::IndexBuffer:
                        return std::pair<VkPipelineStageFlags2, VkAccessFlags2>{
                            VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT, VK_ACCESS_2_INDEX_READ_BIT};
                    case RHI::ResourceState::HostRead:
                        return std::pair<VkPipelineStageFlags2, VkAccessFlags2>{
                            VK_PIPELINE_STAGE_2_HOST_BIT, VK_ACCESS_2_HOST_READ_BIT};
                    default:
                        throw std::invalid_argument("Unsupported buffer resource state");
                    }
                };
                const auto [srcStage, srcAccess] = state(transition.before);
                const auto [dstStage, dstAccess] = state(transition.after);
                VkBufferMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2};
                barrier.srcStageMask = srcStage;
                barrier.srcAccessMask = srcAccess;
                barrier.dstStageMask = dstStage;
                barrier.dstAccessMask = dstAccess;
                barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                barrier.buffer = resource->storage->handle;
                barrier.offset = 0;
                barrier.size = VK_WHOLE_SIZE;
                VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
                dependency.bufferMemoryBarrierCount = 1;
                dependency.pBufferMemoryBarriers = &barrier;
                retainedResources.push_back(resource->storage);
                vkCmdPipelineBarrier2(buffer, &dependency);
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
                indexBufferBound = false;
                indexCapacity = 0;
                boundBindings.clear();
                requiredBindings.clear();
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
                retainedResources.push_back(pipeline->storage);
                vkCmdBindPipeline(
                    buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline->storage->pipeline);
                requiredBindings = pipeline->vertexBindings;
                pipelineBound = true;
            }

            void BindVertexBuffer(std::uint32_t binding,
                                  RHI::Buffer& source,
                                  std::uint64_t offset) override
            {
                auto* vertex = dynamic_cast<VulkanBuffer*>(&source);
                if (!rendering || !vertex || vertex->device != device ||
                    binding >= maxVertexBindings || offset >= vertex->GetDesc().size ||
                    !(static_cast<std::uint32_t>(vertex->GetDesc().usage) &
                      static_cast<std::uint32_t>(RHI::BufferUsage::Vertex)))
                    throw std::invalid_argument("Invalid Vulkan vertex buffer binding");
                retainedResources.push_back(vertex->storage);
                VkDeviceSize bufferOffset = offset;
                vkCmdBindVertexBuffers(buffer, binding, 1, &vertex->storage->handle, &bufferOffset);
                if (std::find(boundBindings.begin(), boundBindings.end(), binding) ==
                    boundBindings.end())
                    boundBindings.push_back(binding);
            }

            void
            BindIndexBuffer(RHI::Buffer& source, RHI::IndexType type, std::uint64_t offset) override
            {
                auto* index = dynamic_cast<VulkanBuffer*>(&source);
                VkIndexType nativeType;
                std::uint64_t elementSize;
                switch (type)
                {
                case RHI::IndexType::UInt16:
                    nativeType = VK_INDEX_TYPE_UINT16;
                    elementSize = sizeof(std::uint16_t);
                    break;
                case RHI::IndexType::UInt32:
                    nativeType = VK_INDEX_TYPE_UINT32;
                    elementSize = sizeof(std::uint32_t);
                    break;
                default:
                    throw std::invalid_argument("Unsupported index type");
                }
                if (!rendering || !index || index->device != device ||
                    !(static_cast<std::uint32_t>(index->GetDesc().usage) &
                      static_cast<std::uint32_t>(RHI::BufferUsage::Index)) ||
                    offset >= index->GetDesc().size || offset % elementSize != 0 ||
                    index->GetDesc().size - offset < elementSize)
                    throw std::invalid_argument("Invalid Vulkan index buffer binding");
                retainedResources.push_back(index->storage);
                vkCmdBindIndexBuffer(buffer, index->storage->handle, offset, nativeType);
                indexCapacity = (index->GetDesc().size - offset) / elementSize;
                indexBufferBound = true;
            }

            void CopyBuffer(RHI::Buffer& source,
                            RHI::Buffer& destination,
                            std::uint64_t size,
                            std::uint64_t sourceOffset,
                            std::uint64_t destinationOffset) override
            {
                auto* src = dynamic_cast<VulkanBuffer*>(&source);
                auto* dst = dynamic_cast<VulkanBuffer*>(&destination);
                if (rendering || !src || !dst || src == dst || src->device != device ||
                    dst->device != device ||
                    !(static_cast<std::uint32_t>(src->GetDesc().usage) &
                      static_cast<std::uint32_t>(RHI::BufferUsage::TransferSrc)) ||
                    !(static_cast<std::uint32_t>(dst->GetDesc().usage) &
                      static_cast<std::uint32_t>(RHI::BufferUsage::TransferDst)) ||
                    size == 0 || sourceOffset > src->GetDesc().size ||
                    size > src->GetDesc().size - sourceOffset ||
                    destinationOffset > dst->GetDesc().size ||
                    size > dst->GetDesc().size - destinationOffset)
                    throw std::invalid_argument("Invalid Vulkan buffer copy");
                retainedResources.push_back(src->storage);
                retainedResources.push_back(dst->storage);
                VkBufferCopy region{sourceOffset, destinationOffset, size};
                vkCmdCopyBuffer(buffer, src->storage->handle, dst->storage->handle, 1, &region);
            }

            void ValidateDraw() const
            {
                if (!rendering || !pipelineBound || !viewportSet)
                    throw std::logic_error("Draw requires rendering, a pipeline and a viewport");
                for (auto binding : requiredBindings)
                    if (std::find(boundBindings.begin(), boundBindings.end(), binding) ==
                        boundBindings.end())
                        throw std::logic_error("Draw requires all vertex buffers to be bound");
            }

            void Draw(std::uint32_t vertexCount, std::uint32_t firstVertex) override
            {
                ValidateDraw();
                if (!vertexCount)
                    throw std::invalid_argument("Draw requires vertices");
                vkCmdDraw(buffer, vertexCount, 1, firstVertex, 0);
            }

            void DrawIndexed(std::uint32_t indexCount,
                             std::uint32_t firstIndex,
                             std::int32_t vertexOffset) override
            {
                ValidateDraw();
                if (!indexBufferBound)
                    throw std::logic_error("DrawIndexed requires an index buffer");
                if (!indexCount || firstIndex > indexCapacity ||
                    indexCount > indexCapacity - firstIndex)
                    throw std::out_of_range("DrawIndexed index range exceeds the buffer");
                vkCmdDrawIndexed(buffer, indexCount, 1, firstIndex, vertexOffset, 0);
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

            std::unique_ptr<RHI::Buffer> CreateBuffer(const RHI::BufferDesc& desc) override
            {
                auto buffer = std::make_unique<VulkanBuffer>(device_, desc);
                buffer->Initialize(physical_);
                return buffer;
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
                {
                    Check(vkDeviceWaitIdle(device_), "vkDeviceWaitIdle");
                    for (std::size_t i = 0; i < frames_.size(); ++i)
                        if (!frameActive_ || i != currentFrame_)
                            frames_[i].commands.retainedResources.clear();
                }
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
            VkPhysicalDeviceProperties deviceProperties{};
            vkGetPhysicalDeviceProperties(physical_, &deviceProperties);
            for (auto& frame : frames_)
            {
                frame.commands.maxVertexBindings = deviceProperties.limits.maxVertexInputBindings;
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
            Check(vkCreatePipelineLayout(device_, &layout, nullptr, &pipeline->storage->layout),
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
            VkPhysicalDeviceProperties properties{};
            vkGetPhysicalDeviceProperties(physical_, &properties);
            if (desc.vertexBindings.size() > properties.limits.maxVertexInputBindings ||
                desc.vertexAttributes.size() > properties.limits.maxVertexInputAttributes)
                throw std::invalid_argument("Too many vertex bindings or attributes");
            std::vector<VkVertexInputBindingDescription> bindings;
            std::vector<VkVertexInputAttributeDescription> attributes;
            for (const auto& binding : desc.vertexBindings)
            {
                if (binding.binding >= properties.limits.maxVertexInputBindings ||
                    binding.stride > properties.limits.maxVertexInputBindingStride ||
                    std::find(pipeline->vertexBindings.begin(),
                              pipeline->vertexBindings.end(),
                              binding.binding) != pipeline->vertexBindings.end())
                    throw std::invalid_argument("Invalid or duplicate vertex binding");
                pipeline->vertexBindings.push_back(binding.binding);
                bindings.push_back({binding.binding,
                                    binding.stride,
                                    binding.perInstance ? VK_VERTEX_INPUT_RATE_INSTANCE
                                                        : VK_VERTEX_INPUT_RATE_VERTEX});
            }
            for (const auto& attribute : desc.vertexAttributes)
            {
                if (attribute.location >= properties.limits.maxVertexInputAttributes ||
                    attribute.offset > properties.limits.maxVertexInputAttributeOffset ||
                    std::find(pipeline->vertexBindings.begin(),
                              pipeline->vertexBindings.end(),
                              attribute.binding) == pipeline->vertexBindings.end() ||
                    std::any_of(attributes.begin(),
                                attributes.end(),
                                [&](const auto& item)
                                { return item.location == attribute.location; }))
                    throw std::invalid_argument("Invalid or duplicate vertex attribute");
                VkFormat format = VK_FORMAT_UNDEFINED;
                switch (attribute.format)
                {
                case RHI::Format::RG32_Float:
                    format = VK_FORMAT_R32G32_SFLOAT;
                    break;
                case RHI::Format::RGB32_Float:
                    format = VK_FORMAT_R32G32B32_SFLOAT;
                    break;
                default:
                    throw std::invalid_argument("Unsupported vertex attribute format");
                }
                VkFormatProperties formatProperties{};
                vkGetPhysicalDeviceFormatProperties(physical_, format, &formatProperties);
                if (!(formatProperties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT))
                    throw std::invalid_argument("Device does not support vertex attribute format");
                attributes.push_back(
                    {attribute.location, attribute.binding, format, attribute.offset});
            }
            VkPipelineVertexInputStateCreateInfo vertexInput{
                VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            vertexInput.vertexBindingDescriptionCount = static_cast<std::uint32_t>(bindings.size());
            vertexInput.pVertexBindingDescriptions = bindings.data();
            vertexInput.vertexAttributeDescriptionCount =
                static_cast<std::uint32_t>(attributes.size());
            vertexInput.pVertexAttributeDescriptions = attributes.data();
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
            info.layout = pipeline->storage->layout;
            Check(vkCreateGraphicsPipelines(
                      device_, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline->storage->pipeline),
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
                    frame.commands.retainedResources.clear();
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
            WaitIdle();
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
            frame.commands.retainedResources.clear();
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
