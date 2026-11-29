#pragma once
#include "Core/ISystem.hpp"
namespace Eugenix
{
    struct SceneAssets;

    class IRenderer : public ISystem
    {
    public:
        virtual void RenderFrame() = 0;
        virtual void WaitIdle() = 0;
        virtual void ReplaceSceneAssets(const SceneAssets&)
        {
        }
    };
} // namespace Eugenix
