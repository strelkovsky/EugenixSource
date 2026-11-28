#pragma once
#include "IRenderer.hpp"
namespace Eugenix
{
    class NullRenderer final : public IRenderer
    {
    public:
        bool Initialize(SystemRegistry&) override
        {
            return true;
        }

        void Shutdown() noexcept override
        {
        }

        void RenderFrame() override
        {
        }

        void WaitIdle() override
        {
        }
    };
} // namespace Eugenix
