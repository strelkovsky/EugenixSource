#pragma once
#include "SystemRegistry.hpp"
namespace Eugenix
{
    class Application final
    {
    public:
        [[nodiscard]] SystemRegistry& GetSystems() noexcept
        {
            return systems_;
        }

        int Run();

    private:
        SystemRegistry systems_;
    };
} // namespace Eugenix
