#pragma once

#include "common/log/logger.hpp"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <ostream>

namespace common::log {

// Defaults to std::clog (stderr). The supplied stream must outlive this sink.
class ConsoleSink final : public ISink {
public:
    explicit ConsoleSink(std::ostream& stream = std::clog);
    void Write(const LogRecord& record) override;
    void Flush() override;
private:
    std::ostream& stream_;
    std::mutex mutex_;
};

enum class FileMode { Append, Truncate };

// Creates missing parent directories; throws if the file cannot be opened.
// No rotation in this version. Use one FileSink instance per path/process.
class FileSink final : public ISink {
public:
    explicit FileSink(const std::filesystem::path& path,
                      FileMode mode = FileMode::Append);
    void Write(const LogRecord& record) override;
    void Flush() override;
private:
    std::ofstream stream_;
    std::mutex mutex_;
};

} // namespace common::log
