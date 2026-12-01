#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace ff {

enum class ErrorCode : std::uint16_t
{
    Ok = 0,
    InvalidArgument,
    OutOfRange,
    InsufficientData, // 数据量不足
    FileNotFound,
    ParseError,
    UnsupportedFormat,
    DeviceNotConnected,
    DeviceBusy,
    AcquisitionFailed,
    Timeout,
    Cancelled,
    CalibrationInvalid,
    CalibrationMissing,
    NumericalFailure,
    GpuContextLost,
    QueueFull,
    InternalError
};

struct Error
{
    ErrorCode code = ErrorCode::Ok;
    std::string message;
    std::string context; // 模块名 / 文件名 / 帧序号

    [[nodiscard]] std::string ToString() const {
        return "[" + std::to_string(static_cast<int>(code)) + "] " + message +
               (context.empty() ? "" : " @" + context);
    }
};

[[nodiscard]] inline Error MakeError(ErrorCode code, std::string message,
                                     std::string context = {}) {
    return Error{code, std::move(message), std::move(context)};
}

template <typename T>
class Result {
public:
    Result(T value) : storage_(std::in_place_index<0>, std::move(value)) {}
    Result(Error error): storage_(std::in_place_index<1>, std::move(error)) {}

    [[nodiscard]] static Result Success(T value) { 
        return Result(std::move(value)); 
    }
    [[nodiscard]] static Result Failure(Error e)  { 
        return Result(std::move(e)); 
    }

    [[nodiscard]] bool HasValue() const noexcept { 
        return storage_.index() == 0; 
    } 
    [[nodiscard]] const T& GetValue() const { 
        return std::get<0>(storage_); 
    }
    [[nodiscard]] T& GetValue() {
        return std::get<0>(storage_); 
    }
    [[nodiscard]] const Error& GetError() const { 
        return std::get<1>(storage_); 
    }
    explicit operator bool() const noexcept { 
        return HasValue(); 
    }

private:
    std::variant<T, Error> storage_;
};

using Status = Result<std::monostate>;

[[nodiscard]] inline Status OK() { 
    return Status::Success(std::monostate{}); 
}

} // namespace ff
