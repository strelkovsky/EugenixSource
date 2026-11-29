#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

// Resource wrappers may be released after recording a command: the backend retains
// recorded buffers, textures, binding sets and pipelines until submission completes.
// A binding set retains its layout and bound resources. The device must outlive
// all resource wrappers. The API is currently single-threaded.
namespace Eugenix::RHI
{
    enum class Backend : std::uint8_t
    {
        Vulkan,
        OpenGL
    };

    enum class Format : std::uint8_t
    {
        Undefined,
        RGBA8_UNorm,
        RGBA8_SRGB,
        BGRA8_UNorm,
        BGRA8_SRGB,
        RG32_Float,
        RGB32_Float,
        D32_Float,
        RGBA32_Float,
        RGBA16_Float,
        R8_UNorm
    };

    enum class BufferUsage : std::uint32_t
    {
        None = 0,
        Vertex = 1,
        Index = 2,
        Uniform = 4,
        Storage = 8,
        TransferSrc = 16,
        TransferDst = 32
    };

    constexpr BufferUsage operator|(BufferUsage a, BufferUsage b) noexcept
    {
        return static_cast<BufferUsage>(static_cast<std::uint32_t>(a) |
                                        static_cast<std::uint32_t>(b));
    }

    enum class IndexType : std::uint8_t
    {
        UInt16,
        UInt32
    };

    enum class MemoryUsage : std::uint8_t
    {
        GPUOnly,
        CPUToGPU,
        GPUToCPU
    };

    enum class ResourceState : std::uint8_t
    {
        Undefined,
        CopySource,
        CopyDestination,
        HostRead,
        VertexBuffer,
        IndexBuffer,
        UniformBuffer,
        ShaderResource,
        StorageRead,
        StorageWrite,
        StorageReadWrite,
        RenderTarget,
        DepthWrite,
        DepthRead,
        Present
    };

    struct Extent2D
    {
        std::uint32_t width = 0;
        std::uint32_t height = 0;
    };

    struct Offset2D
    {
        std::uint32_t x = 0;
        std::uint32_t y = 0;
    };

    constexpr std::uint32_t GetMipLevelCount(Extent2D extent) noexcept
    {
        return std::bit_width(std::max(extent.width, extent.height));
    }

    // The caller supplies a level within the texture's mip chain.
    constexpr Extent2D GetMipExtent(Extent2D extent, std::uint32_t level) noexcept
    {
        return {std::max(1u, extent.width >> level), std::max(1u, extent.height >> level)};
    }

    struct BufferDesc
    {
        std::uint64_t size = 0;
        BufferUsage usage = BufferUsage::None;
        MemoryUsage memory = MemoryUsage::GPUOnly;
        std::string debugName;
    };

    enum class TextureUsage : std::uint32_t
    {
        Sampled = 1,
        TransferDst = 2,
        TransferSrc = 4,
        DepthAttachment = 8,
        ColorAttachment = 16
    };

    constexpr TextureUsage operator|(TextureUsage a, TextureUsage b) noexcept
    {
        return static_cast<TextureUsage>(static_cast<std::uint32_t>(a) |
                                         static_cast<std::uint32_t>(b));
    }

    // 2D textures have one array layer. Attachments use a single mip.
    struct TextureDesc
    {
        Extent2D extent;
        Format format = Format::Undefined;
        std::string debugName;
        TextureUsage usage = TextureUsage::Sampled;
        std::uint32_t mipLevels = 1;
    };

    class Resource
    {
    public:
        virtual ~Resource() = default;
        Resource(const Resource&) = delete;
        Resource& operator=(const Resource&) = delete;

    protected:
        Resource() = default;
    };

    class Buffer : public Resource
    {
    public:
        [[nodiscard]] virtual const BufferDesc& GetDesc() const noexcept = 0;
        // Map covers the complete buffer allocation. GPUOnly buffers cannot be mapped.
        // Flush/Invalidate require a mapped buffer and a non-empty in-bounds range.
        [[nodiscard]] virtual void* Map() = 0;
        virtual void Unmap() = 0;
        virtual void Flush(std::uint64_t offset, std::uint64_t size) = 0;
        virtual void Invalidate(std::uint64_t offset, std::uint64_t size) = 0;
    };

    class Texture : public Resource
    {
    public:
        [[nodiscard]] virtual const TextureDesc& GetDesc() const noexcept = 0;
    };

    enum class Filter : std::uint8_t
    {
        Nearest,
        Linear
    };

    enum class AddressMode : std::uint8_t
    {
        Repeat,
        ClampToEdge
    };

    struct SamplerDesc
    {
        Filter minFilter = Filter::Linear;
        Filter magFilter = Filter::Linear;
        AddressMode addressMode = AddressMode::Repeat;
        Filter mipFilter = Filter::Nearest;
        float maxLod = 0.0f;
    };

    class Sampler : public Resource
    {
    };

    enum class ShaderStage : std::uint8_t
    {
        Vertex,
        Fragment
    };

    enum class BindingType : std::uint8_t
    {
        CombinedImageSampler,
        UniformBuffer
    };

    // Each set contains one binding. Sampled textures may form a fixed-size array.
    struct BindingLayoutDesc
    {
        std::uint32_t binding = 0;
        BindingType type = BindingType::CombinedImageSampler;
        ShaderStage stage = ShaderStage::Fragment;
        std::uint32_t descriptorCount = 1;
    };

    class BindingLayout : public Resource
    {
    };

    struct SampledTextureBinding
    {
        Texture* texture = nullptr;
        Sampler* sampler = nullptr;
    };

    // Use the exact layout supplied to the pipeline. The layout selects which
    // resource fields are required. Buffer offsets must meet device alignment.
    struct BindingSetDesc
    {
        BindingLayout* layout = nullptr;
        Texture* texture = nullptr;
        Sampler* sampler = nullptr;
        Buffer* buffer = nullptr;
        std::uint64_t bufferOffset = 0;
        std::uint64_t bufferRange = 0; // Zero covers the rest of the buffer.
        // Use this instead of texture/sampler for a sampled texture array.
        std::span<const SampledTextureBinding> sampledTextures{};
    };

    class BindingSet : public Resource
    {
    };

    struct ShaderDesc
    {
        ShaderStage stage;
        std::span<const std::uint32_t> bytecode;
    };

    class Shader : public Resource
    {
    public:
        [[nodiscard]] virtual ShaderStage GetStage() const noexcept = 0;
    };

    struct VertexBinding
    {
        std::uint32_t binding = 0;
        std::uint32_t stride = 0;
        bool perInstance = false;
    };

    struct VertexAttribute
    {
        std::uint32_t location = 0;
        std::uint32_t binding = 0;
        Format format = Format::Undefined;
        std::uint32_t offset = 0;
    };

    enum class DepthCompare : std::uint8_t
    {
        Less,
        LessOrEqual
    };

    struct GraphicsPipelineDesc
    {
        Shader* vertexShader = nullptr;
        Shader* fragmentShader = nullptr;
        Format colorFormat = Format::Undefined;
        std::vector<VertexBinding> vertexBindings;
        std::vector<VertexAttribute> vertexAttributes;
        // Set index corresponds to the layout's position in this array.
        std::vector<BindingLayout*> bindingLayouts;
        // Формат включает тест глубины. Сравнение и запись настраиваются отдельно.
        Format depthFormat = Format::Undefined;
        DepthCompare depthCompare = DepthCompare::Less;
        bool depthWrite = true;
        // Форматы выходов фрагментного шейдера после основного цвета.
        std::vector<Format> additionalColorFormats;
        bool alphaBlend = false;
    };

    class GraphicsPipeline : public Resource
    {
    };

    struct TextureBarrier
    {
        Texture* texture = nullptr;
        ResourceState before = ResourceState::Undefined;
        ResourceState after = ResourceState::ShaderResource;
        std::uint32_t baseMipLevel = 0;
        std::uint32_t levelCount = 0; // Zero covers all remaining levels.
    };

    struct BufferBarrier
    {
        Buffer* buffer = nullptr;
        ResourceState before = ResourceState::Undefined;
        ResourceState after = ResourceState::VertexBuffer;
    };

    struct ClearColor
    {
        float r = 0;
        float g = 0;
        float b = 0;
        float a = 1;
    };

    struct ColorAttachment
    {
        Texture* texture = nullptr;
        ClearColor clearColor;
    };

    struct DepthAttachment
    {
        Texture* texture = nullptr;
        float clearDepth = 1.0f;
        bool store = false;
        // Загружает глубину, сохранённую предыдущим проходом.
        bool load = false;
    };

    class CommandList
    {
    public:
        virtual ~CommandList() = default;
        // Attachments must be in RenderTarget and DepthWrite respectively.
        // По умолчанию глубина очищается и не сохраняется после прохода.
        void BeginRendering(Texture& texture, ClearColor color, DepthAttachment depth = {})
        {
            const ColorAttachment attachment{&texture, color};
            BeginRendering(std::span{&attachment, 1}, depth);
        }
        virtual void BeginRendering(std::span<const ColorAttachment>,
                                    DepthAttachment depth = {}) = 0;
        virtual void BeginDepthRendering(DepthAttachment depth) = 0;
        virtual void EndRendering() = 0;
        virtual void SetViewportAndScissor(Extent2D extent, Offset2D offset = {}) = 0;
        virtual void SetScissor(Extent2D extent, Offset2D offset = {}) = 0;
        virtual void BindPipeline(GraphicsPipeline&) = 0;
        virtual void BindResourceSet(std::uint32_t setIndex, BindingSet&) = 0;
        virtual void BindVertexBuffer(std::uint32_t binding, Buffer&, std::uint64_t offset = 0) = 0;
        // Offset is in bytes and must be aligned to the selected index type.
        virtual void BindIndexBuffer(Buffer&, IndexType, std::uint64_t offset = 0) = 0;
        // Distinct buffers must have TransferSrc/TransferDst usage respectively.
        // Copy and barriers are valid outside a rendering scope. The caller supplies
        // the barriers required for subsequent resource use.
        virtual void CopyBuffer(Buffer& source,
                                Buffer& destination,
                                std::uint64_t size,
                                std::uint64_t sourceOffset = 0,
                                std::uint64_t destinationOffset = 0) = 0;
        // Копирует один целый плотно упакованный mip-уровень цветовой текстуры.
        // Buffer offsets must be aligned to the texel size; the caller supplies image barriers.
        virtual void CopyBufferToTexture(Buffer& source,
                                         Texture& destination,
                                         std::uint64_t sourceOffset = 0,
                                         std::uint32_t mipLevel = 0) = 0;
        virtual void CopyTextureToBuffer(Texture& source,
                                         Buffer& destination,
                                         std::uint64_t destinationOffset = 0,
                                         std::uint32_t mipLevel = 0) = 0;
        // Requires Sampled, TransferSrc and TransferDst usage. All levels must be
        // in CopyDestination with level zero populated. Leaves all in ShaderResource.
        virtual void GenerateMipmaps(Texture&) = 0;
        virtual void Draw(std::uint32_t vertexCount, std::uint32_t firstVertex = 0) = 0;
        // firstIndex is measured in indices; vertexOffset is added to each index.
        // The caller must ensure the resulting indices refer to valid vertex data.
        // DrawIndexed renders one instance with the specified instance index.
        virtual void DrawIndexed(std::uint32_t indexCount,
                                 std::uint32_t firstIndex = 0,
                                 std::int32_t vertexOffset = 0,
                                 std::uint32_t firstInstance = 0) = 0;
        virtual void Barrier(const TextureBarrier&) = 0;
        virtual void Barrier(const BufferBarrier&) = 0;
    };

    struct FrameContext
    {
        // A successfully acquired slot is idle and its CPU-visible data may be updated.
        std::uint32_t frameIndex = 0;
        std::uint64_t frameNumber = 0;
        CommandList* commands = nullptr;
        Texture* backbuffer = nullptr;
    };

    class Swapchain
    {
    public:
        virtual ~Swapchain() = default;
        [[nodiscard]] virtual Extent2D GetExtent() const noexcept = 0;
    };

    class Device
    {
    public:
        virtual ~Device() = default;
        [[nodiscard]] virtual Backend GetBackend() const noexcept = 0;
        [[nodiscard]] virtual std::unique_ptr<Buffer> CreateBuffer(const BufferDesc&) = 0;
        [[nodiscard]] virtual std::unique_ptr<Texture> CreateTexture(const TextureDesc&) = 0;
        [[nodiscard]] virtual std::unique_ptr<Sampler> CreateSampler(const SamplerDesc&) = 0;
        [[nodiscard]] virtual std::unique_ptr<BindingLayout>
        CreateBindingLayout(const BindingLayoutDesc&) = 0;
        [[nodiscard]] virtual std::unique_ptr<BindingSet>
        CreateBindingSet(const BindingSetDesc&) = 0;
        [[nodiscard]] virtual std::unique_ptr<Shader> CreateShader(const ShaderDesc&) = 0;
        [[nodiscard]] virtual std::unique_ptr<GraphicsPipeline>
        CreateGraphicsPipeline(const GraphicsPipelineDesc&) = 0;
        // A null result means this frame should be skipped.
        virtual FrameContext* BeginFrame(Swapchain&) = 0;
        virtual void EndFrame(Swapchain&, FrameContext&) = 0;
        virtual void WaitIdle() = 0;
    };
} // namespace Eugenix::RHI
