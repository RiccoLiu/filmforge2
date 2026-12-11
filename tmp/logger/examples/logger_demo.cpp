#include "common/log/logger.hpp"
#include "common/log/sinks.hpp"
#include <iostream>
#include <thread>

using namespace common::log;

int main() {
    LoggerOptions options;
    options.min_level = LogLevel::Debug;
    options.queue_capacity = 256;
    Logger logger(options, {{std::make_shared<ConsoleSink>(), LogLevel::Info},
                            {std::make_shared<FileSink>("logs/scan.log"), LogLevel::Debug}});
    logger.Log(LogLevel::Info, "Start scanning", "scanner", COMMON_LOG_SOURCE);
    std::thread capture([&] {
        for (int i = 0; i < 5; ++i)
            logger.Log(LogLevel::Debug, "Captured frame " + std::to_string(i),
                       "camera", COMMON_LOG_SOURCE);
    });
    capture.join();
    logger.Log(LogLevel::Info, "Scan finished", "scanner", COMMON_LOG_SOURCE);
    auto result = logger.Shutdown();
    const auto stats = logger.GetStats();
    std::cout << "accepted=" << stats.accepted << ", dispatched=" << stats.dispatched
              << ", write_errors=" << stats.sink_write_errors << '\n';
    return result == FlushStatus::Flushed && stats.sink_write_errors == 0 ? 0 : 1;
}
