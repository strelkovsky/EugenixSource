#pragma once
#include <string>
#include <string_view>
#include <vector>

namespace Eugenix
{
    enum class LogLevel
    {
        Info,
        Warning,
        Error
    };

    struct LogEntry
    {
        LogLevel level;
        std::string text;
    };

    using LogFunction = void (*)(LogLevel level, std::string_view category, std::string_view message);

    void Log(LogLevel level, std::string_view category, std::string_view message);
    [[nodiscard]] std::vector<LogEntry> GetRecentLog();
} // namespace Eugenix
