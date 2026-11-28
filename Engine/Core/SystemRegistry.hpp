#pragma once
#include "ISystem.hpp"
#include "InterfaceFactory.hpp"
#include <concepts>
#include <memory>
#include <stdexcept>
#include <string>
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
            CheckRegistration(typeid(Interface));
            auto system = std::make_unique<Implementation>(std::forward<Args>(args)...);
            auto& instance = static_cast<Interface&>(*system);
            return Add(instance, std::move(system));
        }

        // Модуль должен оставаться загруженным до остановки и уничтожения реестра.
        template <std::derived_from<ISystem> Interface>
        Interface& RegisterFromFactory(CreateInterfaceFn factory, const char* name)
        {
            CheckRegistration(typeid(Interface));
            if (!factory || !name || !*name)
                throw std::invalid_argument("A factory and an interface version are required");
            int status = static_cast<int>(InterfaceResult::Unsupported);
            auto* instance = static_cast<Interface*>(factory(name, &status));
            if (!instance || status != static_cast<int>(InterfaceResult::Ok))
                throw std::runtime_error(std::string("Module does not provide ") + name);
            return Add(*instance, {});
        }

        template <std::derived_from<ISystem> T> [[nodiscard]] T* TryGet() const noexcept
        {
            const auto it = lookup_.find(std::type_index(typeid(T)));
            return it == lookup_.end() ? nullptr : static_cast<T*>(it->second);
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
                    if (!system.instance->Initialize(*this))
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
                systems_[--initializedCount_].instance->Shutdown();
        }

    private:
        struct RegisteredSystem
        {
            ISystem* instance;
            std::unique_ptr<ISystem> owner;
        };

        void CheckRegistration(std::type_index key) const
        {
            if (sealed_)
                throw std::logic_error("System registry is sealed");
            if (lookup_.contains(key))
                throw std::logic_error("System already registered");
        }

        template <std::derived_from<ISystem> Interface>
        Interface& Add(Interface& instance, std::unique_ptr<ISystem> owner)
        {
            systems_.push_back({&instance, std::move(owner)});
            try
            {
                lookup_.emplace(typeid(Interface), &instance);
            }
            catch (...)
            {
                systems_.pop_back();
                throw;
            }
            return instance;
        }

        std::vector<RegisteredSystem> systems_;
        std::unordered_map<std::type_index, void*> lookup_;
        std::size_t initializedCount_ = 0;
        bool sealed_ = false;
    };
} // namespace Eugenix
