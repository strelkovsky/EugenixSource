#pragma once
#include "Core/ISystem.hpp"
namespace Eugenix
{
    class IRenderer : public ISystem
    {
    public:
        virtual void RenderFrame() = 0;
        virtual void WaitIdle() = 0;
    };
} // namespace Eugenix
