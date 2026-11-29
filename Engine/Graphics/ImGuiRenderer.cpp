#include "ImGuiRenderer.hpp"
#include "imgui_vert.hpp"
#include "imgui_frag.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Eugenix
{
    namespace
    {
        void EnsureBuffer(RHI::Device& device,
                          std::unique_ptr<RHI::Buffer>& buffer,
                          std::size_t bytes,
                          RHI::BufferUsage usage,
                          const char* name)
        {
            if (!buffer || buffer->GetDesc().size < bytes)
                buffer = device.CreateBuffer({bytes, usage, RHI::MemoryUsage::CPUToGPU, name});
        }
    } // namespace

    void ImGuiRenderer::Prepare(RHI::Device& device, RHI::CommandList& commands, RHI::Format format)
    {
        if (!font_)
        {
            unsigned char* pixels = nullptr;
            int width = 0, height = 0;
            ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
            const auto size = static_cast<std::size_t>(width) * height * 4;
            font_ = device.CreateTexture(
                {.extent = {static_cast<std::uint32_t>(width), static_cast<std::uint32_t>(height)},
                 .format = RHI::Format::RGBA8_UNorm,
                 .debugName = "ImGui font",
                 .usage = RHI::TextureUsage::Sampled | RHI::TextureUsage::TransferDst});
            auto staging = device.CreateBuffer({size,
                                                RHI::BufferUsage::TransferSrc,
                                                RHI::MemoryUsage::CPUToGPU,
                                                "ImGui font upload"});
            std::memcpy(staging->Map(), pixels, size);
            staging->Flush(0, size);
            staging->Unmap();
            commands.Barrier(RHI::TextureBarrier{
                font_.get(), RHI::ResourceState::Undefined, RHI::ResourceState::CopyDestination});
            commands.CopyBufferToTexture(*staging, *font_);
            commands.Barrier(RHI::TextureBarrier{font_.get(),
                                                 RHI::ResourceState::CopyDestination,
                                                 RHI::ResourceState::ShaderResource});
            layout_ = device.CreateBindingLayout({});
            sampler_ = device.CreateSampler({.addressMode = RHI::AddressMode::ClampToEdge});
            bindings_ = device.CreateBindingSet(
                {.layout = layout_.get(), .texture = font_.get(), .sampler = sampler_.get()});
        }
        if (!pipeline_ || format_ != format)
        {
            const auto vertex =
                device.CreateShader({RHI::ShaderStage::Vertex, Shaders::imgui_vert});
            const auto fragment =
                device.CreateShader({RHI::ShaderStage::Fragment, Shaders::imgui_frag});
            pipeline_ = device.CreateGraphicsPipeline(
                {.vertexShader = vertex.get(),
                 .fragmentShader = fragment.get(),
                 .colorFormat = format,
                 .vertexBindings = {{0, sizeof(ImDrawVert)}},
                 .vertexAttributes = {{0, 0, RHI::Format::RG32_Float, offsetof(ImDrawVert, pos)},
                                      {1, 0, RHI::Format::RG32_Float, offsetof(ImDrawVert, uv)},
                                      {2, 0, RHI::Format::RGBA8_UNorm, offsetof(ImDrawVert, col)}},
                 .bindingLayouts = {layout_.get()},
                 .alphaBlend = true});
            format_ = format;
        }
    }

    void ImGuiRenderer::Draw(RHI::Device& device,
                             RHI::CommandList& commands,
                             ImGuiFrameBuffers& buffers,
                             const ImDrawData& data,
                             RHI::Extent2D extent) const
    {
        if (data.TotalIdxCount == 0 || data.DisplaySize.x <= 0 || data.DisplaySize.y <= 0)
            return;
        const auto vertexBytes = static_cast<std::size_t>(data.TotalVtxCount) * sizeof(ImDrawVert);
        const auto indexBytes = static_cast<std::size_t>(data.TotalIdxCount) * sizeof(ImDrawIdx);
        // У каждого кадра в полёте свой буфер. Рендерер уже дождался fence этого слота.
        EnsureBuffer(
            device, buffers.vertices, vertexBytes, RHI::BufferUsage::Vertex, "ImGui vertices");
        EnsureBuffer(device, buffers.indices, indexBytes, RHI::BufferUsage::Index, "ImGui indices");
        auto* vertices = static_cast<ImDrawVert*>(buffers.vertices->Map());
        auto* indices = static_cast<ImDrawIdx*>(buffers.indices->Map());
        for (const auto* list : data.CmdLists)
        {
            for (auto vertex : list->VtxBuffer)
            {
                vertex.pos.x = (vertex.pos.x - data.DisplayPos.x) / data.DisplaySize.x * 2 - 1;
                vertex.pos.y = (vertex.pos.y - data.DisplayPos.y) / data.DisplaySize.y * 2 - 1;
                *vertices++ = vertex;
            }
            std::memcpy(indices, list->IdxBuffer.Data, list->IdxBuffer.size_in_bytes());
            indices += list->IdxBuffer.Size;
        }
        buffers.vertices->Flush(0, vertexBytes);
        buffers.indices->Flush(0, indexBytes);
        buffers.vertices->Unmap();
        buffers.indices->Unmap();

        const auto bind = [&]
        {
            commands.SetViewportAndScissor(extent);
            commands.BindPipeline(*pipeline_);
            commands.BindResourceSet(0, *bindings_);
            commands.BindVertexBuffer(0, *buffers.vertices);
            commands.BindIndexBuffer(*buffers.indices,
                                     sizeof(ImDrawIdx) == 2 ? RHI::IndexType::UInt16
                                                            : RHI::IndexType::UInt32);
        };
        bind();

        const auto width = static_cast<float>(extent.width);
        const auto height = static_cast<float>(extent.height);
        const float scaleX = width / data.DisplaySize.x;
        const float scaleY = height / data.DisplaySize.y;
        std::uint32_t indexBase = 0;
        std::int32_t vertexBase = 0;
        for (const auto* list : data.CmdLists)
        {
            for (const auto& draw : list->CmdBuffer)
            {
                if (draw.UserCallback == ImDrawCallback_ResetRenderState)
                    bind();
                if (draw.UserCallback || draw.GetTexID() != ImTextureID{1} || !draw.ElemCount)
                    continue;
                // ClipRect задаётся в координатах окна; при HiDPI scissor измеряется в пикселях.
                const auto x1 = std::floor(
                    std::clamp((draw.ClipRect.x - data.DisplayPos.x) * scaleX, 0.0f, width));
                const auto y1 = std::floor(
                    std::clamp((draw.ClipRect.y - data.DisplayPos.y) * scaleY, 0.0f, height));
                const auto x2 = std::ceil(
                    std::clamp((draw.ClipRect.z - data.DisplayPos.x) * scaleX, 0.0f, width));
                const auto y2 = std::ceil(
                    std::clamp((draw.ClipRect.w - data.DisplayPos.y) * scaleY, 0.0f, height));
                if (x1 >= x2 || y1 >= y2)
                    continue;
                commands.SetScissor(
                    {static_cast<std::uint32_t>(x2 - x1), static_cast<std::uint32_t>(y2 - y1)},
                    {static_cast<std::uint32_t>(x1), static_cast<std::uint32_t>(y1)});
                commands.DrawIndexed(draw.ElemCount,
                                     indexBase + draw.IdxOffset,
                                     vertexBase + static_cast<std::int32_t>(draw.VtxOffset));
            }
            indexBase += list->IdxBuffer.Size;
            vertexBase += list->VtxBuffer.Size;
        }
    }
} // namespace Eugenix
