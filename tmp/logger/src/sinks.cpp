#include "common/log/sinks.hpp"

#include <stdexcept>

namespace common::log {
namespace {
void WriteLine(std::ostream& stream, const std::string& line) {
    stream << line << '\n';
    if (!stream) throw std::ios_base::failure("log stream write failed");
}
void FlushStream(std::ostream& stream) {
    stream.flush();
    if (!stream) throw std::ios_base::failure("log stream flush failed");
}
} // namespace

ConsoleSink::ConsoleSink(std::ostream& stream) : stream_(stream) {}
void ConsoleSink::Write(const LogRecord& record) {
    auto line = FormatRecord(record);
    std::lock_guard<std::mutex> lock(mutex_);
    WriteLine(stream_, line);
}
void ConsoleSink::Flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    FlushStream(stream_);
}

FileSink::FileSink(const std::filesystem::path& path, FileMode mode) {
    if (path.empty()) throw std::invalid_argument("empty log file path");
    if (mode != FileMode::Append && mode != FileMode::Truncate)
        throw std::invalid_argument("invalid file mode");
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path());
    const auto flags = std::ios::out | std::ios::binary |
        (mode == FileMode::Append ? std::ios::app : std::ios::trunc);
    stream_.open(path, flags);
    if (!stream_) throw std::ios_base::failure("cannot open log file");
}
void FileSink::Write(const LogRecord& record) {
    auto line = FormatRecord(record);
    std::lock_guard<std::mutex> lock(mutex_);
    WriteLine(stream_, line);
}
void FileSink::Flush() {
    std::lock_guard<std::mutex> lock(mutex_);
    FlushStream(stream_);
}
} // namespace common::log
