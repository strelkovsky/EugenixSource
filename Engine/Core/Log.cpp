#include "Log.hpp"
#include <deque>
#include <iostream>
#include <mutex>
#include <utility>

namespace Eugenix
{
    namespace
    {
        std::mutex mutex;
        std::deque<LogEntry> history;
        constexpr std::size_t historyLimit = 64;
    } // namespace

    void Log(LogLevel level, std::string_view category, std::string_view message)
    {
        const auto severity = level == LogLevel::Error     ? "ERROR"
                              : level == LogLevel::Warning ? "WARN"
                                                           : "INFO";
        std::string text;
        text.append("[").append(severity).append("] [").append(category).append("] ").append(
            message);
        const std::lock_guard lock(mutex);
        std::clog << text << '\n';
        history.push_back({level, std::move(text)});
        if (history.size() > historyLimit)
            history.pop_front();
    }

    std::vector<LogEntry> GetRecentLog()
    {
        const std::lock_guard lock(mutex);
        return {history.begin(), history.end()};
    }
} // namespace Eugenix
