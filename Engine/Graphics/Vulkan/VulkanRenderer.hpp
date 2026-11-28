#pragma once
#include "Graphics/IRenderer.hpp"
#include "VulkanBackend.hpp"
#include <filesystem>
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
        RHI::Format pipelineFormat_ = RHI::Format::Undefined;
    };
} // namespace Eugenix
