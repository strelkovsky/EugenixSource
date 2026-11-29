#include "DebugConsole.hpp"
#include "Core/Log.hpp"
#include <sstream>
#include <utility>

namespace Eugenix
{
    bool DebugConsole::Initialize(SystemRegistry&)
    {
        Log(LogLevel::Info, "Console", "Press ` to open the console. Type help for commands.");
        return true;
    }

    void DebugConsole::Shutdown() noexcept
    {
        open_ = colliders_ = useRay_ = reloadRequested_ = false;
    }

    void DebugConsole::SetOpen(bool open) noexcept
    {
        open_ = open;
    }

    void DebugConsole::Execute(std::string_view commandLine)
    {
        const std::string line(commandLine);
        std::istringstream words(line);
        std::string command, argument, trailing;
        if (!(words >> command))
            return;
        words >> argument >> trailing;
        Log(LogLevel::Info, "Console", "> " + line);

        if (command == "help" && argument.empty())
            Log(LogLevel::Info, "Console", "help, reload, colliders [on|off], use_ray [on|off]");
        else if (command == "reload" && argument.empty())
            reloadRequested_ = true;
        else if ((command == "colliders" || command == "use_ray") && trailing.empty() &&
                 (argument.empty() || argument == "on" || argument == "off"))
        {
            auto& enabled = command == "colliders" ? colliders_ : useRay_;
            enabled = argument.empty() ? !enabled : argument == "on";
            Log(LogLevel::Info, "Console", command + (enabled ? " on" : " off"));
        }
        else
            Log(LogLevel::Warning, "Console", "Unknown command or arguments. Type help.");
    }

    bool DebugConsole::TakeReloadRequest() noexcept
    {
        return std::exchange(reloadRequested_, false);
    }
} // namespace Eugenix
