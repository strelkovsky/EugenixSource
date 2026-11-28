#pragma once
#include "Graphics/IRenderer.hpp"
#include "VulkanBackend.hpp"
namespace Eugenix
{
    class VulkanRenderer final : public IRenderer
    {
    public:
        bool Initialize(SystemRegistry&) override;
        void Shutdown() noexcept override;
        void RenderFrame() override;
        void WaitIdle() override;

    private:
        Vulkan::Context context_;
        std::unique_ptr<RHI::Shader> vertexShader_;
        std::unique_ptr<RHI::Shader> fragmentShader_;
        std::unique_ptr<RHI::GraphicsPipeline> pipeline_;
        std::unique_ptr<RHI::Buffer> vertexBuffer_;
        std::unique_ptr<RHI::Buffer> vertexStaging_;
        std::unique_ptr<RHI::Buffer> indexBuffer_;
        std::unique_ptr<RHI::Buffer> indexStaging_;
        RHI::Format pipelineFormat_ = RHI::Format::Undefined;
    };
} // namespace Eugenix
