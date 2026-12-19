#pragma once

#include "nplex-cpp/client.hpp"
#include <format>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <iostream>
#include <syncstream>
#include <thread>

#if __has_include(<spdlog/spdlog.h>)
#include <spdlog/spdlog.h>
#define NPLEX_HAS_SPDLOG 1
#endif

/**
 * @file
 * @brief Basic example of a logger implementation.
 *
 * The classes in this file serve as examples of how to implement
 * loggers in nplex. They cover basic logging scenarios.
 */

 namespace nplex {

/**
 * Simple logger implementation using only the C++ standard library.
 * 
 * This class is not performant and should only be used for simple logging scenarios.
 */
class simple_logger final : public nplex::logger
{
  public:

    simple_logger(log_level_e level = log_level_e::INFO) : logger(level) {}

    void log(log_level_e severity, const std::string &msg) override
    {
        // Get the current time
        auto now = std::chrono::system_clock::now();
        auto now_time_t = std::chrono::system_clock::to_time_t(now);
        auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

        // Format the time
        std::ostringstream time_stream;
        time_stream << std::put_time(std::localtime(&now_time_t), "%Y-%m-%d %H:%M:%S")
                    << '.' << std::setfill('0') << std::setw(3) << now_ms.count();

        // Get the thread ID
        auto thread_id = std::this_thread::get_id();
        auto thread_num = std::hash<std::thread::id>{}(thread_id);

        // Format the severity
        const char *str_severity = nullptr;
        switch (severity)
        {
            case log_level_e::TRACE: str_severity = "[TRACE]"; break;
            case log_level_e::DEBUG: str_severity = "[DEBUG]"; break;
            case log_level_e::INFO:  str_severity = "[INFO] "; break;
            case log_level_e::WARN:  str_severity = "[WARN] "; break;
            case log_level_e::ERROR: str_severity = "[ERROR]"; break;
            default:                 str_severity = "[PANIC]"; break;
        }

        // Format and print the log message
        std::osyncstream out(std::cout);
        out << std::format("{} [{}] {} - {}\n", time_stream.str(), thread_num, str_severity, msg);
    }
};

#ifdef NPLEX_HAS_SPDLOG
/**
 * Example of a logger implementation using spdlog.
 * 
 * This logger is only available if spdlog is installed and included.
 */

class spdlog_logger : public logger
{
  public:

    explicit spdlog_logger(log_level_e level = log_level_e::INFO) : logger{level} {}

    void log(log_level_e severity, const std::string &msg) override {
        spdlog::log(to_spdlog_level(severity), "{}", msg);
    }

  private:

    static constexpr spdlog::level::level_enum to_spdlog_level(log_level_e severity) noexcept {
        switch (severity) {
            case log_level_e::TRACE: return spdlog::level::trace;
            case log_level_e::DEBUG: return spdlog::level::debug;
            case log_level_e::INFO:  return spdlog::level::info;
            case log_level_e::WARN:  return spdlog::level::warn;
            case log_level_e::ERROR: return spdlog::level::err;
            default:                 return spdlog::level::info;
        }
    }
};
#endif
#undef NPLEX_HAS_SPDLOG

} // namespace nplex
