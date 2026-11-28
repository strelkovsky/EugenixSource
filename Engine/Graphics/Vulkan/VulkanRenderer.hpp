#pragma once
#include "Graphics/IRenderer.hpp"
#include "VulkanBackend.hpp"
#include <chrono>
#include <filesystem>
#include <vector>
namespace Eugenix
{
    struct ImageData;

    class VulkanRenderer final : public IRenderer
    {
    public:
        explicit VulkanRenderer(std::filesystem::path texturePath = {},
                                std::filesystem::path normalMapPath = {},
                                std::filesystem::path specularMapPath = {},
                                std::filesystem::path roughnessMapPath = {},
                                std::filesystem::path metallicMapPath = {});

        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        void RenderFrame() override;
        void WaitIdle() override;

    private:
        struct FrameResources
        {
            std::unique_ptr<RHI::Texture> depth;
            std::unique_ptr<RHI::Buffer> matrices;
            std::unique_ptr<RHI::BindingSet> matrixBindings;
        };

        struct SampledTexture
        {
            std::unique_ptr<RHI::Texture> texture;
            std::unique_ptr<RHI::Buffer> staging;
            std::unique_ptr<RHI::BindingSet> bindings;
        };

        SampledTexture PrepareTexture(const ImageData& image, RHI::Format format, const char* name);
        static void UploadTexture(RHI::CommandList& commands, SampledTexture& sampled);

        std::filesystem::path texturePath_;
        std::filesystem::path normalMapPath_;
        std::filesystem::path specularMapPath_;
        std::filesystem::path roughnessMapPath_;
        std::filesystem::path metallicMapPath_;
        Vulkan::Context context_;
        std::unique_ptr<RHI::Shader> vertexShader_;
        std::unique_ptr<RHI::Shader> fragmentShader_;
        std::unique_ptr<RHI::GraphicsPipeline> pipeline_;
        std::unique_ptr<RHI::Buffer> vertexBuffer_;
        std::unique_ptr<RHI::Buffer> vertexStaging_;
        std::unique_ptr<RHI::Buffer> indexBuffer_;
        std::unique_ptr<RHI::Buffer> indexStaging_;
        SampledTexture albedo_;
        SampledTexture normalMap_;
        SampledTexture reflectionMap_;
        std::unique_ptr<RHI::Sampler> sampler_;
        std::unique_ptr<RHI::BindingLayout> textureLayout_;
        std::unique_ptr<RHI::BindingLayout> matrixLayout_;
        std::vector<FrameResources> frames_;
        std::chrono::steady_clock::time_point previousFrameTime_;
        float animationSeconds_ = 0.0f;
        float cameraYaw_ = 0.0f;
        float cameraPitch_ = 0.0f;
        RHI::Format pipelineFormat_ = RHI::Format::Undefined;
    };
} // namespace Eugenix
