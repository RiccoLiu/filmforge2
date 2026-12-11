#include "common/log/logger.hpp"
#include "common/log/sinks.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace common::log;
using namespace std::chrono_literals;

#define CHECK(expr) do { if (!(expr)) throw std::runtime_error( \
    std::string(__func__) + ": " #expr); } while (false)

class MemorySink : public ISink {
public:
    void Write(const LogRecord& record) override {
        std::lock_guard<std::mutex> lock(mutex_);
        records_.push_back(record);
    }
    void Flush() override { ++flushes; }
    std::vector<LogRecord> Records() {
        std::lock_guard<std::mutex> lock(mutex_);
        return records_;
    }
    std::atomic<int> flushes{0};
private:
    std::mutex mutex_;
    std::vector<LogRecord> records_;
};

// A deterministic full-queue setup: the first record is held inside the worker.
class GateSink : public MemorySink {
public:
    GateSink() : entered_(entered_promise_.get_future()), release_(release_promise_.get_future()) {}
    void Write(const LogRecord& record) override {
        if (first_) {
            first_ = false;
            entered_promise_.set_value();
            release_.wait();
        }
        MemorySink::Write(record);
    }
    void WaitEntered() { entered_.wait(); }
    void Release() { release_promise_.set_value(); }
private:
    bool first_ = true;
    std::promise<void> entered_promise_, release_promise_;
    std::future<void> entered_, release_;
};

LoggerOptions Options(LogMode mode, std::size_t capacity = 16,
                      OverflowPolicy overflow = OverflowPolicy::Block) {
    LoggerOptions options;
    options.mode = mode;
    options.queue_capacity = capacity;
    options.overflow = overflow;
    options.min_level = LogLevel::Trace;
    return options;
}

template<class F>
void ExpectInvalid(F&& f) {
    bool caught = false;
    try { f(); } catch (const std::invalid_argument&) { caught = true; }
    CHECK(caught);
}

void Validation() {
    auto sink = std::make_shared<MemorySink>();
    ExpectInvalid([&] { Logger logger(Options(LogMode::Async, 0), {{sink}}); });
    ExpectInvalid([&] { Logger logger(Options(LogMode::Sync), {}); });
    ExpectInvalid([&] { Logger logger(Options(LogMode::Sync), {{nullptr}}); });
    ExpectInvalid([&] { Logger logger(Options(LogMode::Sync), {{sink, static_cast<LogLevel>(99)}}); });
    Logger logger(Options(LogMode::Sync), {{sink}});
    ExpectInvalid([&] { logger.Log(LogLevel::Off, "bad"); });
    ExpectInvalid([&] { logger.SetLevel(static_cast<LogLevel>(99)); });
}

void SyncFiltering() {
    auto all = std::make_shared<MemorySink>();
    auto errors = std::make_shared<MemorySink>();
    Logger logger(Options(LogMode::Sync), {{all}, {errors, LogLevel::Error}});
    logger.SetLevel(LogLevel::Info);
    CHECK(!logger.IsEnabled(LogLevel::Debug));
    CHECK(logger.Log(LogLevel::Debug, "debug") == LogStatus::Filtered);
    CHECK(logger.Log(LogLevel::Info, "info", "camera", COMMON_LOG_SOURCE) == LogStatus::Accepted);
    CHECK(logger.Log(LogLevel::Error, "error") == LogStatus::Accepted);
    auto records = all->Records();
    CHECK(records.size() == 2);
    CHECK(records[0].category == "camera");
    CHECK(records[0].source_line > 0);
    CHECK(records[0].source_function == "SyncFiltering");
    CHECK(records[0].thread_id == std::this_thread::get_id());
    CHECK(errors->Records().size() == 1);
    logger.SetLevel(LogLevel::Off);
    CHECK(logger.Log(LogLevel::Critical, "off") == LogStatus::Filtered);
    logger.SetLevel(LogLevel::Info);
    CHECK(logger.Flush() == FlushStatus::Flushed);
    CHECK(logger.Shutdown() == FlushStatus::Flushed);
    CHECK(logger.Shutdown() == FlushStatus::Flushed);
    CHECK(logger.IsClosed());
    CHECK(logger.Flush() == FlushStatus::Closed);
    CHECK(logger.Log(LogLevel::Info, "closed") == LogStatus::Closed);
    CHECK(logger.Log(LogLevel::Debug, "filtered even when closed") == LogStatus::Filtered);
    auto stats = logger.GetStats();
    CHECK(stats.accepted == 2 && stats.dispatched == 2 && stats.filtered == 3);
    CHECK(stats.rejected_closed == 1 && all->flushes == 2 && errors->flushes == 2);
}

void AsyncOwnershipAndBarrier() {
    auto sink = std::make_shared<GateSink>();
    Logger logger(Options(LogMode::Async, 4), {{sink}});
    logger.Log(LogLevel::Info, "gate");
    sink->WaitEntered();
    const auto caller = std::this_thread::get_id();
    LogStatus accepted;
    {
        std::string message = "original", category = "camera", file = "a.cpp", function = "capture";
        accepted = logger.Log(LogLevel::Info, message, category, {file, 12, function});
        message.assign("changed"); category.clear(); file.clear(); function.clear();
    }
    sink->Release();
    CHECK(accepted == LogStatus::Accepted);
    CHECK(logger.Flush() == FlushStatus::Flushed);
    auto records = sink->Records();
    CHECK(records.size() == 2 && records[1].message == "original");
    CHECK(records[1].category == "camera" && records[1].source_file == "a.cpp");
    CHECK(records[1].source_function == "capture" && records[1].source_line == 12);
    CHECK(records[1].thread_id == caller);
    CHECK(sink->flushes == 1);
    CHECK(logger.Shutdown() == FlushStatus::Flushed);
    CHECK(sink->flushes == 2);
}

void DropNewestAndFlush() {
    auto sink = std::make_shared<GateSink>();
    Logger logger(Options(LogMode::Async, 1, OverflowPolicy::DropNewest), {{sink}});
    auto first = logger.Log(LogLevel::Info, "first");
    sink->WaitEntered();
    auto second = logger.Log(LogLevel::Info, "second");
    auto third = logger.Log(LogLevel::Error, "third");
    auto flushing = std::async(std::launch::async, [&] { return logger.Flush(); });
    const auto pending = flushing.wait_for(20ms);
    sink->Release();
    CHECK(first == LogStatus::Accepted && second == LogStatus::Accepted);
    CHECK(third == LogStatus::Dropped && pending == std::future_status::timeout);
    CHECK(flushing.get() == FlushStatus::Flushed);
    auto records = sink->Records();
    CHECK(records.size() == 2 && records[0].message == "first" && records[1].message == "second");
    CHECK(logger.GetStats().dropped == 1);
}

void BlockingProducer() {
    auto sink = std::make_shared<GateSink>();
    Logger logger(Options(LogMode::Async, 1), {{sink}});
    logger.Log(LogLevel::Info, "first");
    sink->WaitEntered();
    logger.Log(LogLevel::Info, "second");
    auto pushing = std::async(std::launch::async, [&] { return logger.Log(LogLevel::Info, "third"); });
    auto pending = pushing.wait_for(20ms);
    sink->Release();
    CHECK(pending == std::future_status::timeout);
    CHECK(pushing.get() == LogStatus::Accepted);
    CHECK(logger.Shutdown() == FlushStatus::Flushed);
    CHECK(sink->Records().size() == 3);
}

void ConcurrentShutdown() {
    auto sink = std::make_shared<GateSink>();
    Logger logger(Options(LogMode::Async, 1), {{sink}});
    logger.Log(LogLevel::Info, "first");
    sink->WaitEntered();
    logger.Log(LogLevel::Info, "second");
    auto pushing = std::async(std::launch::async, [&] { return logger.Log(LogLevel::Info, "third"); });
    auto flushing = std::async(std::launch::async, [&] { return logger.Flush(); });
    auto closing = std::async(std::launch::async, [&] { return logger.Shutdown(); });
    auto closing2 = std::async(std::launch::async, [&] { return logger.Shutdown(); });
    auto push_ready = pushing.wait_for(2s);
    auto flush_ready = flushing.wait_for(2s);
    sink->Release();
    CHECK(push_ready == std::future_status::ready && flush_ready == std::future_status::ready);
    CHECK(pushing.get() == LogStatus::Closed && flushing.get() == FlushStatus::Closed);
    CHECK(closing.get() == FlushStatus::Flushed && closing2.get() == FlushStatus::Flushed);
    CHECK(sink->Records().size() == 2 && sink->flushes == 1);
    CHECK(logger.GetStats().rejected_closed == 1);
}

class BadSink : public ISink {
public:
    void Write(const LogRecord&) override { throw std::runtime_error("write failed"); }
    void Flush() override { throw 42; }
};

void SinkIsolation() {
    for (auto mode : {LogMode::Sync, LogMode::Async}) {
        auto good = std::make_shared<MemorySink>();
        Logger logger(Options(mode), {{std::make_shared<BadSink>()}, {good}});
        CHECK(logger.Log(LogLevel::Error, "still delivered") == LogStatus::Accepted);
        CHECK(logger.Flush() == FlushStatus::SinkError);
        CHECK(good->Records().size() == 1);
        CHECK(logger.Shutdown() == FlushStatus::SinkError);
        auto stats = logger.GetStats();
        CHECK(stats.sink_write_errors == 1 && stats.sink_flush_errors == 2);
        CHECK(stats.dispatched == 1 && good->flushes == 2);
    }
}

class RecursiveSink : public ISink {
public:
    Logger* logger = nullptr;
    LogStatus write_status = LogStatus::Accepted;
    FlushStatus flush_status = FlushStatus::Flushed;
    FlushStatus shutdown_status = FlushStatus::Flushed;
    void Write(const LogRecord&) override {
        write_status = logger->Log(LogLevel::Info, "recursive");
        flush_status = logger->Flush();
        shutdown_status = logger->Shutdown();
    }
    void Flush() override {}
};

void Reentrancy() {
    for (auto mode : {LogMode::Sync, LogMode::Async}) {
        auto sink = std::make_shared<RecursiveSink>();
        Logger logger(Options(mode), {{sink}});
        sink->logger = &logger;
        CHECK(logger.Log(LogLevel::Info, "outer") == LogStatus::Accepted);
        CHECK(logger.Shutdown() == FlushStatus::Flushed);
        CHECK(sink->write_status == LogStatus::Reentrant);
        CHECK(sink->flush_status == FlushStatus::Reentrant && sink->shutdown_status == FlushStatus::Reentrant);
        CHECK(logger.GetStats().rejected_reentrant == 1);
    }
}

void MultipleProducers() {
    auto sink = std::make_shared<MemorySink>();
    Logger logger(Options(LogMode::Async, 32), {{sink}});
    constexpr int threads = 6, per_thread = 1000;
    std::atomic<int> failed{0};
    std::vector<std::thread> workers;
    for (int t = 0; t < threads; ++t) {
        workers.emplace_back([&, t] {
            for (int i = 0; i < per_thread; ++i) {
                if (logger.Log(LogLevel::Info, std::to_string(t) + ":" + std::to_string(i)) != LogStatus::Accepted)
                    ++failed;
            }
        });
    }
    for (auto& worker : workers) worker.join();
    CHECK(logger.Shutdown() == FlushStatus::Flushed);
    auto records = sink->Records();
    CHECK(failed == 0 && records.size() == threads * per_thread);
    std::set<std::string> unique;
    std::vector<int> next(threads, 0);
    for (auto& record : records) {
        unique.insert(record.message);
        auto pos = record.message.find(':');
        int t = std::stoi(record.message.substr(0, pos));
        int i = std::stoi(record.message.substr(pos + 1));
        CHECK(t >= 0 && t < threads);
        CHECK(i == next[t]++);
    }
    CHECK(unique.size() == records.size());
    auto stats = logger.GetStats();
    CHECK(stats.accepted == records.size() && stats.dispatched == records.size() && stats.dropped == 0);
}

struct TempDir {
    std::filesystem::path path = std::filesystem::temp_directory_path() /
        ("common_logger_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    ~TempDir() { std::error_code ec; std::filesystem::remove_all(path, ec); }
};
std::string ReadFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    CHECK(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void FileAndConsole() {
    TempDir dir;
    auto path = dir.path / "nested" / "test.log";
    std::ostringstream console;
    {
        Logger logger(Options(LogMode::Async), {{std::make_shared<FileSink>(path)}, {std::make_shared<ConsoleSink>(console)}});
        logger.Log(LogLevel::Info, "first\nline\tend\r", "camera");
        // No explicit Shutdown: destructor drains and flushes.
    }
    auto first = ReadFile(path);
    CHECK(first == console.str());
    CHECK(first.find("first\\nline\\tend\\r") != std::string::npos);
    CHECK(std::count(first.begin(), first.end(), '\n') == 1);
    {
        Logger logger(Options(LogMode::Sync), {{std::make_shared<FileSink>(path)}});
        logger.Log(LogLevel::Warn, "second");
    }
    auto appended = ReadFile(path);
    CHECK(appended.substr(0, first.size()) == first);
    CHECK(appended.find("second") != std::string::npos);
    {
        Logger logger(Options(LogMode::Sync), {{std::make_shared<FileSink>(path, FileMode::Truncate)}});
        logger.Log(LogLevel::Info, "third");
    }
    auto truncated = ReadFile(path);
    CHECK(truncated.find("first") == std::string::npos && truncated.find("third") != std::string::npos);
    bool failed = false;
    try { FileSink invalid(dir.path); } catch (const std::exception&) { failed = true; }
    CHECK(failed);
}

void TimestampAndEscaping() {
    LogRecord record{std::chrono::system_clock::time_point{} + 123ms,
                     LogLevel::Info, std::this_thread::get_id(), "cam", std::string("a\0b", 3),
                     "", 0, ""};
    auto line = FormatRecord(record);
    CHECK(line.find("[1970-01-01T00:00:00.123Z] [INFO]") == 0);
    CHECK(line.find("a\\x00b") != std::string::npos);
}

int main() {
    using Test = void(*)();
    const std::pair<const char*, Test> tests[] = {
        {"validation", Validation}, {"sync filtering", SyncFiltering},
        {"async ownership and barrier", AsyncOwnershipAndBarrier},
        {"drop newest and flush", DropNewestAndFlush}, {"blocking producer", BlockingProducer},
        {"concurrent shutdown", ConcurrentShutdown}, {"sink isolation", SinkIsolation},
        {"reentrancy", Reentrancy}, {"multiple producers", MultipleProducers},
        {"file and console", FileAndConsole}, {"timestamp and escaping", TimestampAndEscaping}
    };
    for (const auto& test : tests) {
        try { test.second(); std::cout << "PASS " << test.first << '\n'; }
        catch (const std::exception& e) { std::cerr << "FAIL " << test.first << ": " << e.what() << '\n'; return 1; }
    }
    return 0;
}
