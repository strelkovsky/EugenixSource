#pragma once
#include "RHI/RHI.hpp"

struct ImDrawData;

namespace Eugenix
{
    struct ImGuiFrameBuffers
    {
        std::unique_ptr<RHI::Buffer> vertices;
        std::unique_ptr<RHI::Buffer> indices;
    };

    class ImGuiRenderer final
    {
    public:
        void Prepare(RHI::Device& device, RHI::CommandList& commands, RHI::Format format);
        void Draw(RHI::Device& device,
                  RHI::CommandList& commands,
                  ImGuiFrameBuffers& buffers,
                  const ImDrawData& data,
                  RHI::Extent2D extent) const;

    private:
        std::unique_ptr<RHI::BindingLayout> layout_;
        std::unique_ptr<RHI::Texture> font_;
        std::unique_ptr<RHI::Sampler> sampler_;
        std::unique_ptr<RHI::BindingSet> bindings_;
        std::unique_ptr<RHI::GraphicsPipeline> pipeline_;
        RHI::Format format_ = RHI::Format::Undefined;
    };
} // namespace Eugenix
