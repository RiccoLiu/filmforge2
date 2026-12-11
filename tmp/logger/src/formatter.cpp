#include "common/log/logger.hpp"

#include <ctime>
#include <iomanip>
#include <locale>
#include <sstream>

namespace common::log {

std::string_view ToString(LogLevel level) noexcept {
    switch (level) {
    case LogLevel::Trace: return "TRACE";
    case LogLevel::Debug: return "DEBUG";
    case LogLevel::Info: return "INFO";
    case LogLevel::Warn: return "WARN";
    case LogLevel::Error: return "ERROR";
    case LogLevel::Critical: return "CRITICAL";
    case LogLevel::Off: return "OFF";
    }
    return "UNKNOWN";
}

namespace {
// Keep each record on one physical line; preserve UTF-8 bytes as-is.
void Escape(std::ostream& out, std::string_view value) {
    constexpr char hex[] = "0123456789ABCDEF";
    for (unsigned char ch : value) {
        switch (ch) {
        case '\n': out << "\\n"; break;
        case '\r': out << "\\r"; break;
        case '\t': out << "\\t"; break;
        case '\\': out << "\\\\"; break;
        default:
            if (ch < 0x20 || ch == 0x7f)
                out << "\\x" << hex[ch >> 4] << hex[ch & 15];
            else
                out.put(static_cast<char>(ch));
        }
    }
}

void WriteTime(std::ostream& out, std::chrono::system_clock::time_point tp) {
    using namespace std::chrono;
    const auto sec = floor<seconds>(tp);
    const auto ms = duration_cast<milliseconds>(tp - sec).count();
    const auto value = system_clock::to_time_t(sec);
    std::tm utc{};
#ifdef _WIN32
    const bool ok = ::gmtime_s(&utc, &value) == 0;
#else
    const bool ok = ::gmtime_r(&value, &utc) != nullptr;
#endif
    if (!ok) { out << "invalid-time"; return; }
    out << std::put_time(&utc, "%Y-%m-%dT%H:%M:%S")
        << '.' << std::setw(3) << std::setfill('0') << ms << 'Z';
}
} // namespace

std::string FormatRecord(const LogRecord& record) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << '[';
    WriteTime(out, record.timestamp);
    out << "] [" << ToString(record.level) << "] [tid=" << record.thread_id << ']';
    if (!record.category.empty()) {
        out << " [";
        Escape(out, record.category);
        out << ']';
    }
    if (!record.source_file.empty() || !record.source_function.empty() || record.source_line) {
        out << " [";
        Escape(out, record.source_file);
        out << ':' << record.source_line << ' ';
        Escape(out, record.source_function);
        out << ']';
    }
    out << ' ';
    Escape(out, record.message);
    if (!out) throw std::ios_base::failure("log formatting failed");
    return out.str();
}
} // namespace common::log
