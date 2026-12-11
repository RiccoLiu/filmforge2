#include "common/log/logger.hpp"
#include "common/concurrency/blocking_queue.hpp"

#include <atomic>
#include <future>
#include <mutex>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <variant>

namespace common::log {
namespace {
bool ValidLevel(LogLevel level) noexcept {
    return level >= LogLevel::Trace && level <= LogLevel::Off;
}
bool Enabled(LogLevel level, LogLevel threshold) noexcept {
    return ValidLevel(level) && level != LogLevel::Off && level >= threshold;
}

// A same-thread stack detects A -> B -> A recursion as well as A -> A.
// It cannot detect cross-thread cycles; sinks must not create those dependencies.
class DispatchScope {
public:
    explicit DispatchScope(const void* owner) noexcept
        : owner_(owner), previous_(current_) { current_ = this; }
    ~DispatchScope() { current_ = previous_; }
    DispatchScope(const DispatchScope&) = delete;
    DispatchScope& operator=(const DispatchScope&) = delete;
    static bool Contains(const void* owner) noexcept {
        for (auto* p = current_; p; p = p->previous_)
            if (p->owner_ == owner) return true;
        return false;
    }
private:
    const void* owner_;
    const DispatchScope* previous_;
    static thread_local const DispatchScope* current_;
};
thread_local const DispatchScope* DispatchScope::current_ = nullptr;

using Counter = std::atomic<std::uint64_t>;
void Increment(Counter& c) noexcept { c.fetch_add(1, std::memory_order_relaxed); }
std::uint64_t Read(const Counter& c) noexcept { return c.load(std::memory_order_relaxed); }

using FlushRequest = std::promise<FlushStatus>;
using WorkItem = std::variant<LogRecord, FlushRequest>;
static_assert(std::is_nothrow_move_constructible_v<WorkItem>);
} // namespace

class Logger::Impl {
public:
    Impl(LoggerOptions options, std::vector<SinkConfig> sinks)
        : options_(options), sinks_(std::move(sinks)), level_(options.min_level) {
        Validate();
        // Start only after all state is initialized and configuration validated.
        if (options_.mode == LogMode::Async) {
            queue_ = std::make_unique<BlockingQueue<WorkItem>>(options_.queue_capacity);
            worker_ = std::thread([this] { Run(); });
        }
    }

    LogStatus Log(LogLevel level, std::string_view message,
                  std::string_view category, SourceLocation source) {
        if (!ValidLevel(level) || level == LogLevel::Off)
            throw std::invalid_argument("invalid message log level");
        if (DispatchScope::Contains(this)) return Count(LogStatus::Reentrant);
        // Fast path: no allocation, no queue lock for globally filtered logs.
        if (!IsEnabled(level)) return Count(LogStatus::Filtered);

        LogRecord record{std::chrono::system_clock::now(), level,
                         std::this_thread::get_id(), std::string(category),
                         std::string(message), std::string(source.file),
                         source.line, std::string(source.function)};

        if (!queue_) {
            std::lock_guard<std::mutex> lock(sync_mutex_);
            if (sync_closed_.load(std::memory_order_relaxed))
                return Count(LogStatus::Closed);
            Count(LogStatus::Accepted);
            Dispatch(record);
            return LogStatus::Accepted;
        }

        WorkItem item(std::in_place_type<LogRecord>, std::move(record));
        const auto status = options_.overflow == OverflowPolicy::Block
            ? queue_->Push(std::move(item)) : queue_->TryPush(std::move(item));
        switch (status) {
        case QueueStatus::Success: return Count(LogStatus::Accepted);
        case QueueStatus::Full: return Count(LogStatus::Dropped);
        case QueueStatus::Closed: return Count(LogStatus::Closed);
        default: throw std::logic_error("unexpected queue push status");
        }
    }

    bool IsEnabled(LogLevel level) const noexcept { return Enabled(level, GetLevel()); }
    void SetLevel(LogLevel level) {
        if (!ValidLevel(level)) throw std::invalid_argument("invalid logger threshold");
        level_.store(level, std::memory_order_relaxed);
    }
    LogLevel GetLevel() const noexcept { return level_.load(std::memory_order_relaxed); }
    bool IsClosed() const {
        return queue_ ? queue_->IsClosed() : sync_closed_.load(std::memory_order_relaxed);
    }

    FlushStatus Flush() {
        if (DispatchScope::Contains(this)) return FlushStatus::Reentrant;
        if (!queue_) {
            std::lock_guard<std::mutex> lock(sync_mutex_);
            if (sync_closed_.load(std::memory_order_relaxed)) return FlushStatus::Closed;
            return FlushSinks();
        }

        // Flush is a FIFO control message. Never apply DropNewest to it.
        FlushRequest request;
        auto result = request.get_future();
        WorkItem item(std::in_place_type<FlushRequest>, std::move(request));
        const auto status = queue_->Push(std::move(item));
        if (status == QueueStatus::Closed) return FlushStatus::Closed;
        if (status != QueueStatus::Success) throw std::logic_error("unexpected flush push status");
        return result.get();
    }

    FlushStatus Shutdown() {
        if (DispatchScope::Contains(this)) return FlushStatus::Reentrant;
        // Exactly one caller closes and joins. No lock shared with producers.
        std::lock_guard<std::mutex> shutdown_lock(shutdown_mutex_);
        if (shutdown_complete_) return final_flush_;

        if (queue_) {
            queue_->Close();
            worker_.join(); // Run drains the queue and performs the final flush.
        } else {
            std::lock_guard<std::mutex> lock(sync_mutex_);
            sync_closed_.store(true, std::memory_order_relaxed);
            final_flush_ = FlushSinks();
        }
        shutdown_complete_ = true;
        return final_flush_;
    }

    LoggerStats GetStats() const noexcept {
        return {Read(accepted_), Read(filtered_), Read(dropped_), Read(rejected_closed_),
                Read(rejected_reentrant_), Read(dispatched_), Read(write_errors_),
                Read(flush_errors_)};
    }

private:
    void Validate() const {
        if (options_.mode != LogMode::Sync && options_.mode != LogMode::Async)
            throw std::invalid_argument("invalid logger mode");
        if (options_.overflow != OverflowPolicy::Block && options_.overflow != OverflowPolicy::DropNewest)
            throw std::invalid_argument("invalid overflow policy");
        if (!ValidLevel(options_.min_level)) throw std::invalid_argument("invalid logger threshold");
        if (options_.mode == LogMode::Async && options_.queue_capacity == 0)
            throw std::invalid_argument("async queue capacity must be positive");
        if (sinks_.empty()) throw std::invalid_argument("at least one sink required");
        for (const auto& config : sinks_) {
            if (!config.sink || !ValidLevel(config.min_level))
                throw std::invalid_argument("invalid sink configuration");
        }
    }

    LogStatus Count(LogStatus status) noexcept {
        switch (status) {
        case LogStatus::Accepted: Increment(accepted_); break;
        case LogStatus::Filtered: Increment(filtered_); break;
        case LogStatus::Dropped: Increment(dropped_); break;
        case LogStatus::Closed: Increment(rejected_closed_); break;
        case LogStatus::Reentrant: Increment(rejected_reentrant_); break;
        }
        return status;
    }

    void Dispatch(const LogRecord& record) noexcept {
        DispatchScope scope(this);
        for (const auto& config : sinks_) {
            if (!Enabled(record.level, config.min_level)) continue;
            try { config.sink->Write(record); }
            catch (...) { Increment(write_errors_); }
        }
        Increment(dispatched_);
    }

    FlushStatus FlushSinks() noexcept {
        DispatchScope scope(this);
        bool ok = true;
        for (const auto& config : sinks_) {
            try { config.sink->Flush(); }
            catch (...) { Increment(flush_errors_); ok = false; }
        }
        return ok ? FlushStatus::Flushed : FlushStatus::SinkError;
    }

    void Run() {
        while (auto result = queue_->Pop()) {
            auto& item = *result.value;
            if (auto* record = std::get_if<LogRecord>(&item)) {
                Dispatch(*record);
            } else {
                std::get<FlushRequest>(item).set_value(FlushSinks());
            }
        }
        final_flush_ = FlushSinks();
    }

    const LoggerOptions options_;
    const std::vector<SinkConfig> sinks_;
    std::atomic<LogLevel> level_;
    std::unique_ptr<BlockingQueue<WorkItem>> queue_;
    std::thread worker_;
    std::mutex sync_mutex_;
    std::atomic<bool> sync_closed_{false};
    std::mutex shutdown_mutex_;
    bool shutdown_complete_ = false;
    FlushStatus final_flush_ = FlushStatus::Flushed;
    Counter accepted_{0}, filtered_{0}, dropped_{0}, rejected_closed_{0};
    Counter rejected_reentrant_{0}, dispatched_{0}, write_errors_{0}, flush_errors_{0};
};

Logger::Logger(LoggerOptions options, std::vector<SinkConfig> sinks)
    : impl_(std::make_unique<Impl>(options, std::move(sinks))) {}
Logger::~Logger() noexcept { (void)impl_->Shutdown(); }
LogStatus Logger::Log(LogLevel level, std::string_view message,
                      std::string_view category, SourceLocation source) {
    return impl_->Log(level, message, category, source);
}
bool Logger::IsEnabled(LogLevel level) const noexcept { return impl_->IsEnabled(level); }
void Logger::SetLevel(LogLevel level) { impl_->SetLevel(level); }
LogLevel Logger::GetLevel() const noexcept { return impl_->GetLevel(); }
FlushStatus Logger::Flush() { return impl_->Flush(); }
FlushStatus Logger::Shutdown() { return impl_->Shutdown(); }
bool Logger::IsClosed() const { return impl_->IsClosed(); }
LoggerStats Logger::GetStats() const noexcept { return impl_->GetStats(); }
} // namespace common::log
