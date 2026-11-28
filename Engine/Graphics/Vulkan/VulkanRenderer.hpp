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
                                std::filesystem::path metallicMapPath = {},
                                std::filesystem::path aoMapPath = {});

        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        void RenderFrame() override;
        void WaitIdle() override;

    private:
        struct ObjectResources
        {
            std::unique_ptr<RHI::Buffer> uniforms;
            std::unique_ptr<RHI::BindingSet> bindings;
        };

        struct FrameResources
        {
            std::unique_ptr<RHI::Texture> depth;
            std::unique_ptr<RHI::Texture> shadowDepth;
            std::unique_ptr<RHI::Texture> pointShadowDepth;
            std::unique_ptr<RHI::BindingSet> materialAndShadows;
            std::vector<ObjectResources> objects;
        };

        struct SampledTexture
        {
            std::unique_ptr<RHI::Texture> texture;
            std::unique_ptr<RHI::Buffer> staging;
        };

        SampledTexture PrepareTexture(const ImageData& image, RHI::Format format, const char* name);
        static void UploadTexture(RHI::CommandList& commands, SampledTexture& sampled);

        std::filesystem::path texturePath_;
        std::filesystem::path normalMapPath_;
        std::filesystem::path specularMapPath_;
        std::filesystem::path roughnessMapPath_;
        std::filesystem::path metallicMapPath_;
        std::filesystem::path aoMapPath_;
        Vulkan::Context context_;
        std::unique_ptr<RHI::Shader> vertexShader_;
        std::unique_ptr<RHI::Shader> fragmentShader_;
        std::unique_ptr<RHI::GraphicsPipeline> pipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> shadowPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> pointShadowPipeline_;
        std::unique_ptr<RHI::GraphicsPipeline> lightMarkerPipeline_;
        std::unique_ptr<RHI::Buffer> vertexBuffer_;
        std::unique_ptr<RHI::Buffer> vertexStaging_;
        std::unique_ptr<RHI::Buffer> indexBuffer_;
        std::unique_ptr<RHI::Buffer> indexStaging_;
        SampledTexture albedo_;
        SampledTexture normalMap_;
        SampledTexture reflectionMap_;
        std::unique_ptr<RHI::Sampler> sampler_;
        std::unique_ptr<RHI::Sampler> shadowSampler_;
        std::unique_ptr<RHI::BindingLayout> textureLayout_;
        std::unique_ptr<RHI::BindingLayout> materialAndShadowsLayout_;
        std::unique_ptr<RHI::BindingSet> albedoBindings_;
        std::unique_ptr<RHI::BindingSet> normalBindings_;
        std::unique_ptr<RHI::BindingLayout> objectLayout_;
        std::vector<FrameResources> frames_;
        std::chrono::steady_clock::time_point previousFrameTime_;
        float animationSeconds_ = 0.0f;
        float cameraYaw_ = 0.0f;
        float cameraPitch_ = 0.0f;
        RHI::Format pipelineFormat_ = RHI::Format::Undefined;
    };
} // namespace Eugenix
