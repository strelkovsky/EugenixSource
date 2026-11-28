#pragma once

namespace Eugenix
{
    class SystemRegistry;

    // Shutdown must also be safe after a partially completed Initialize.
    class ISystem
    {
    public:
        virtual ~ISystem() = default;
        virtual bool Initialize(SystemRegistry& systems) = 0;
        virtual void Shutdown() noexcept = 0;
    };
} // namespace Eugenix
