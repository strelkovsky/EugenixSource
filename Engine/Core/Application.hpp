#pragma once
#include "SystemRegistry.hpp"
#include <filesystem>
#include <utility>
namespace Eugenix
{
    class ILevelTransition;
    class ILevelSession;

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
        void SetLevelSession(ILevelSession* session, std::filesystem::path directory)
        {
            session_ = session;
            saveDirectory_ = std::move(directory);
        }

    private:
        SystemRegistry systems_;
        ILevelTransition* transition_ = nullptr;
        ILevelSession* session_ = nullptr;
        std::filesystem::path saveDirectory_;
    };
} // namespace Eugenix
