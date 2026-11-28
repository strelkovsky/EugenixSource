#include "Core/SystemRegistry.hpp"
#include "Graphics/RHI/RHI.hpp"
#include <stdexcept>
#include <string>
#include <vector>
#include <iostream>
using namespace Eugenix;
void check(bool v)
{
    if (!v)
        throw std::runtime_error("test failed");
}

struct IA : ISystem
{
};

struct IB : ISystem
{
};

struct A : IA
{
    std::vector<std::string>& e;
    explicit A(std::vector<std::string>& events) : e(events)
    {
    }

    bool Initialize(SystemRegistry&) override
    {
        e.push_back("init A");
        return true;
    }

    void Shutdown() noexcept override
    {
        e.push_back("stop A");
    }
};

struct B : IB
{
    std::vector<std::string>& e;
    int mode;
    B(std::vector<std::string>& events, int m) : e(events), mode(m)
    {
    }

    bool Initialize(SystemRegistry& r) override
    {
        check(r.TryGet<IA>() != nullptr);
        e.push_back("init B");
        if (mode == 2)
            throw std::runtime_error("expected failure");
        return mode != 1;
    }

    void Shutdown() noexcept override
    {
        e.push_back("stop B");
    }
};
void test(int mode)
{
    std::vector<std::string> e;
    SystemRegistry r;
    r.Register<IA, A>(e);
    r.Register<IB, B>(e, mode);
    bool threw = false;
    try
    {
        check(r.Initialize() == (mode == 0));
    }
    catch (const std::runtime_error&)
    {
        threw = true;
    }
    check(threw == (mode == 2));
    r.Shutdown();
    r.Shutdown();
    check(e == std::vector<std::string>({"init A", "init B", "stop B", "stop A"}));
    bool sealed = false;
    try
    {
        r.Register<IA, A>(e);
    }
    catch (const std::logic_error&)
    {
        sealed = true;
    }
    check(sealed);
}

int main()
{
    try
    {
        test(0);
        test(1);
        test(2);
    }
    catch (const std::exception& e)
    {
        std::cerr << e.what() << '\n';
        return 1;
    }
    std::cout << "Core tests passed\n";
}
