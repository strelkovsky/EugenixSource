#pragma once
#include "SystemRegistry.hpp"
namespace Eugenix
{
    class ILevelTransition;

    class Application final
    {
    public:
        [[nodiscard]] SystemRegistry& GetSystems() noexcept
        {
            return systems_;
        }

        int Run();
        void SetLevelTransition(ILevelTransition* transition) noexcept
        {
            transition_ = transition;
        }

    private:
        SystemRegistry systems_;
        ILevelTransition* transition_ = nullptr;
    };
} // namespace Eugenix
