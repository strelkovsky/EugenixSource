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
        template <std::derived_from<ISystem> Interface,
                  std::derived_from<Interface> Published = Interface>
        Published& RegisterFromFactory(CreateInterfaceFn factory, const char* name)
        {
            CheckRegistration(typeid(Interface));
            if (!factory || !name || !*name)
                throw std::invalid_argument("A factory and an interface version are required");
            int status = static_cast<int>(InterfaceResult::Unsupported);
            auto* instance = static_cast<Published*>(factory(name, &status));
            if (!instance || status != static_cast<int>(InterfaceResult::Ok))
                throw std::runtime_error(std::string("Module does not provide ") + name);
            Add(static_cast<Interface&>(*instance), {});
            return *instance;
        }

        template <std::derived_from<ISystem> System, std::derived_from<ISystem>... Providers>
        void DependsOn()
        {
            auto& dependencies = GetDependencies(typeid(System));
            (dependencies.push_back({typeid(Providers), true}), ...);
        }

        template <std::derived_from<ISystem> System, std::derived_from<ISystem>... Providers>
        void UsesIfPresent()
        {
            auto& dependencies = GetDependencies(typeid(System));
            (dependencies.push_back({typeid(Providers), false}), ...);
        }

        template <std::derived_from<ISystem> T> [[nodiscard]] T* TryGet() const noexcept
        {
            const auto it = lookup_.find(std::type_index(typeid(T)));
            return it == lookup_.end() ? nullptr : static_cast<T*>(systems_[it->second].interface);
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
            startOrder_ = ResolveStartOrder();
            try
            {
                for (const auto index : startOrder_)
                {
                    ++initializedCount_;
                    if (!systems_[index].instance->Initialize(*this))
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
                systems_[startOrder_[--initializedCount_]].instance->Shutdown();
        }

    private:
        struct Dependency
        {
            std::type_index type;
            bool required;
        };

        struct RegisteredSystem
        {
            std::type_index type;
            ISystem* instance;
            void* interface;
            std::unique_ptr<ISystem> owner;
            std::vector<Dependency> dependencies;
        };

        std::vector<Dependency>& GetDependencies(std::type_index system)
        {
            if (sealed_)
                throw std::logic_error("System registry is sealed");
            const auto it = lookup_.find(system);
            if (it == lookup_.end())
                throw std::logic_error(std::string("System not registered: ") + system.name());
            return systems_[it->second].dependencies;
        }

        // Проверяем граф до запуска подсистем и сохраняем порядок для остановки.
        [[nodiscard]] std::vector<std::size_t> ResolveStartOrder() const
        {
            enum class Visit
            {
                Pending,
                Active,
                Done
            };
            std::vector visits(systems_.size(), Visit::Pending);
            std::vector<std::size_t> order;
            order.reserve(systems_.size());
            const auto visit = [&](const auto& self, std::size_t index) -> void
            {
                if (visits[index] == Visit::Done)
                    return;
                const auto& system = systems_[index];
                if (visits[index] == Visit::Active)
                    throw std::logic_error(std::string("Cyclic system dependency: ") +
                                           system.type.name());
                visits[index] = Visit::Active;
                for (const auto& dependency : system.dependencies)
                {
                    const auto provider = lookup_.find(dependency.type);
                    if (provider != lookup_.end())
                        self(self, provider->second);
                    else if (dependency.required)
                        throw std::logic_error(std::string("Missing system dependency: ") +
                                               system.type.name() + " requires " +
                                               dependency.type.name());
                }
                visits[index] = Visit::Done;
                order.push_back(index);
            };
            for (std::size_t i = 0; i < systems_.size(); ++i)
                visit(visit, i);
            return order;
        }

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
            const auto index = systems_.size();
            systems_.push_back({typeid(Interface), &instance, &instance, std::move(owner), {}});
            try
            {
                lookup_.emplace(typeid(Interface), index);
            }
            catch (...)
            {
                systems_.pop_back();
                throw;
            }
            return instance;
        }

        std::vector<RegisteredSystem> systems_;
        std::unordered_map<std::type_index, std::size_t> lookup_;
        std::vector<std::size_t> startOrder_;
        std::size_t initializedCount_ = 0;
        bool sealed_ = false;
    };
} // namespace Eugenix
