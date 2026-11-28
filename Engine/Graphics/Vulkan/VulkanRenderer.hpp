#pragma once
#include "Graphics/IRenderer.hpp"
#include "VulkanBackend.hpp"
#include <chrono>
#include <filesystem>
#include <vector>
namespace Eugenix
{
    class VulkanRenderer final : public IRenderer
    {
    public:
        explicit VulkanRenderer(std::filesystem::path texturePath = {});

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

        std::filesystem::path texturePath_;
        Vulkan::Context context_;
        std::unique_ptr<RHI::Shader> vertexShader_;
        std::unique_ptr<RHI::Shader> fragmentShader_;
        std::unique_ptr<RHI::GraphicsPipeline> pipeline_;
        std::unique_ptr<RHI::Buffer> vertexBuffer_;
        std::unique_ptr<RHI::Buffer> vertexStaging_;
        std::unique_ptr<RHI::Buffer> indexBuffer_;
        std::unique_ptr<RHI::Buffer> indexStaging_;
        std::unique_ptr<RHI::Texture> texture_;
        std::unique_ptr<RHI::Buffer> textureStaging_;
        std::unique_ptr<RHI::Sampler> sampler_;
        std::unique_ptr<RHI::BindingLayout> textureLayout_;
        std::unique_ptr<RHI::BindingSet> textureBindings_;
        std::unique_ptr<RHI::BindingLayout> matrixLayout_;
        std::vector<FrameResources> frames_;
        std::chrono::steady_clock::time_point previousFrameTime_;
        float animationSeconds_ = 0.0f;
        float cameraYaw_ = 0.0f;
        float cameraPitch_ = 0.0f;
        RHI::Format pipelineFormat_ = RHI::Format::Undefined;
    };
} // namespace Eugenix
