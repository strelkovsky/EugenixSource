#pragma once
#include "ISystem.hpp"
#include <concepts>
#include <memory>
#include <stdexcept>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Eugenix
{
    class SystemRegistry final
    {
    public:
        SystemRegistry() = default;
        ~SystemRegistry()
        {
            Shutdown();
        }
        SystemRegistry(const SystemRegistry&) = delete;
        SystemRegistry& operator=(const SystemRegistry&) = delete;

        template <std::derived_from<ISystem> Interface,
                  std::derived_from<Interface> Implementation,
                  class... Args>
        Interface& Register(Args&&... args)
        {
            if (sealed_)
                throw std::logic_error("System registry is sealed");
            const std::type_index key(typeid(Interface));
            if (lookup_.contains(key))
                throw std::logic_error("System already registered");
            auto system = std::make_unique<Implementation>(std::forward<Args>(args)...);
            auto* ptr = system.get();
            systems_.push_back(std::move(system));
            try
            {
                lookup_.emplace(key, static_cast<Interface*>(ptr));
            }
            catch (...)
            {
                systems_.pop_back();
                throw;
            }
            return *ptr;
        }

        template <std::derived_from<ISystem> T> [[nodiscard]] T* TryGet() const noexcept
        {
            const auto it = lookup_.find(std::type_index(typeid(T)));
            return it == lookup_.end() ? nullptr : dynamic_cast<T*>(it->second);
        }

        template <std::derived_from<ISystem> T> [[nodiscard]] T& Get() const
        {
            auto* system = TryGet<T>();
            if (!system)
                throw std::runtime_error("System not registered");
            return *system;
        }

        bool Initialize()
        {
            if (sealed_)
                throw std::logic_error("System registry is already sealed");
            sealed_ = true;
            try
            {
                for (auto& system : systems_)
                {
                    ++initializedCount_;
                    if (!system->Initialize(*this))
                    {
                        Shutdown();
                        return false;
                    }
                }
            }
            catch (...)
            {
                Shutdown();
                throw;
            }
            return true;
        }

        void Shutdown() noexcept
        {
            while (initializedCount_ != 0)
                systems_[--initializedCount_]->Shutdown();
        }

    private:
        std::vector<std::unique_ptr<ISystem>> systems_;
        std::unordered_map<std::type_index, ISystem*> lookup_;
        std::size_t initializedCount_ = 0;
        bool sealed_ = false;
    };
} // namespace Eugenix
