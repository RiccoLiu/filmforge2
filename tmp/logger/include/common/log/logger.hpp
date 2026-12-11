#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace common::log {

enum class LogLevel { Trace, Debug, Info, Warn, Error, Critical, Off };
enum class LogMode { Sync, Async };
enum class OverflowPolicy { Block, DropNewest };

// Accepted means admitted for dispatch, not guaranteed delivery or persistence.
enum class LogStatus { Accepted, Filtered, Dropped, Closed, Reentrant };
enum class FlushStatus { Flushed, SinkError, Closed, Reentrant };

struct LoggerOptions {
    LogMode mode = LogMode::Async;
    LogLevel min_level = LogLevel::Info;
    std::size_t queue_capacity = 4096; // Async only; must be positive.
    OverflowPolicy overflow = OverflowPolicy::Block;
};

// Non-owning input, valid for the duration of Log().
struct SourceLocation {
    std::string_view file;
    std::uint_least32_t line = 0;
    std::string_view function;
};

// Owns all text so that asynchronous dispatch never borrows caller memory.
struct LogRecord {
    std::chrono::system_clock::time_point timestamp;
    LogLevel level;
    std::thread::id thread_id;
    std::string category;
    std::string message;
    std::string source_file;
    std::uint_least32_t source_line;
    std::string source_function;
};

// Default single-line UTF-8-friendly text formatter; timestamp is UTC.
std::string FormatRecord(const LogRecord& record);
std::string_view ToString(LogLevel level) noexcept;

class ISink {
public:
    virtual ~ISink() = default;
    // Record reference is valid only until Write returns. Copy if retaining it.
    // Throw on failure. A Logger isolates exceptions from each sink invocation.
    virtual void Write(const LogRecord& record) = 0;
    virtual void Flush() = 0;
};

struct SinkConfig {
    std::shared_ptr<ISink> sink;
    LogLevel min_level = LogLevel::Trace;
};

// Snapshot counters; not one atomic transaction during concurrent activity.
struct LoggerStats {
    std::uint64_t accepted = 0;
    std::uint64_t filtered = 0;
    std::uint64_t dropped = 0;
    std::uint64_t rejected_closed = 0;
    std::uint64_t rejected_reentrant = 0;
    std::uint64_t dispatched = 0;
    std::uint64_t sink_write_errors = 0;
    std::uint64_t sink_flush_errors = 0;
};

class Logger final {
public:
    explicit Logger(LoggerOptions options, std::vector<SinkConfig> sinks);
    ~Logger() noexcept;
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;
    Logger(Logger&&) = delete;
    Logger& operator=(Logger&&) = delete;

    // Filtered records are not copied into the queue. Invalid levels throw.
    LogStatus Log(LogLevel level, std::string_view message,
                  std::string_view category = {}, SourceLocation source = {});

    // Checks only the global threshold, not the queue/lifecycle/sink state.
    [[nodiscard]] bool IsEnabled(LogLevel level) const noexcept;
    void SetLevel(LogLevel level);
    [[nodiscard]] LogLevel GetLevel() const noexcept;

    // Barrier for previously admitted records. May block even with DropNewest.
    // SinkError reports errors in this flush, not historical Write failures.
    FlushStatus Flush();

    // Irreversible, idempotent; drains accepted records, flushes and joins.
    // Caller still must stop/join external users before destroying Logger.
    FlushStatus Shutdown();
    [[nodiscard]] bool IsClosed() const;
    [[nodiscard]] LoggerStats GetStats() const noexcept;

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace common::log

// C++17 caller-side source capture (C++20 could use std::source_location).
#define COMMON_LOG_SOURCE ::common::log::SourceLocation{__FILE__, __LINE__, __func__}
