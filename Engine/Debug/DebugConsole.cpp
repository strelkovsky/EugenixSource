#include "DebugConsole.hpp"
#include "Core/Log.hpp"
#include <algorithm>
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
        sessionRequest_.reset();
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
            Log(LogLevel::Info,
                "Console",
                "help, reload, save [slot], load [slot], colliders [on|off], use_ray [on|off]");
        else if (command == "reload" && argument.empty())
            reloadRequested_ = true;
        else if ((command == "save" || command == "load") && trailing.empty())
        {
            const bool valid =
                argument.size() <= 32 && std::ranges::all_of(argument,
                                                             [](char c)
                                                             {
                                                                 return (c >= 'a' && c <= 'z') ||
                                                                        (c >= '0' && c <= '9') ||
                                                                        c == '-' || c == '_';
                                                             });
            if (valid)
                sessionRequest_ = SessionRequest{command == "save" ? SessionOperation::Save
                                                                   : SessionOperation::Load,
                                                 argument.empty() ? "quick" : std::move(argument)};
            else
                Log(LogLevel::Warning,
                    "Console",
                    "Use up to 32 lowercase letters, digits, dashes or underscores for a save "
                    "slot");
        }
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

    std::optional<SessionRequest> DebugConsole::TakeSessionRequest() noexcept
    {
        return std::exchange(sessionRequest_, std::nullopt);
    }
} // namespace Eugenix
