#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <array>

#include "result.hpp"
#include "sharedata.hpp"

namespace ff {

enum class PixelFormat : std::uint8_t {
    None = 0,
    Mono8 = 1,
    Mono12 = 2,
    Mono16 = 3, 
    RGB8 = 4,
};

[[nodiscard]] inline const char* ToString(const PixelFormat& fmt) {
    constexpr std::array<const char*, 5> names = { 
        "None", "Mono8", "Mono12", "Mono16", "RGB8"};
    return names[static_cast<std::size_t>(fmt)];
}

[[nodiscard]] constexpr std::size_t BytesPerPixel(const PixelFormat& f) noexcept {
    switch (f) {
    case PixelFormat::None:   return 0;
    case PixelFormat::Mono8:  return 1;
    case PixelFormat::Mono12:
    case PixelFormat::Mono16: return 2;
    case PixelFormat::RGB8:   return 3;
    }
    return 0;
}

inline std::string GetPoolName(std::uint32_t width, std::uint32_t height, PixelFormat fmt) {
    std::string name;
    name.append("_").append(std::to_string(width))
        .append("_").append(std::to_string(height))
        .append("_").append(ToString(fmt));
    return name;
}

class Frame : public ShareData {
public:
    [[nodiscard]] static std::shared_ptr<Frame> Acquire(std::uint32_t width, std::uint32_t height,
                                                        PixelFormat fmt) {
        std::uint32_t bytes_per_pixel = static_cast<std::uint32_t>(BytesPerPixel(fmt));
        std::uint32_t stride = width * static_cast<std::uint32_t>(bytes_per_pixel);

        if (bytes_per_pixel <= 0 || stride <= 0 || width <= 0 || height <= 0) {
            return nullptr;
        }

        std::string pool_name = GetPoolName(width, height, fmt);
        auto frame = ShareDataPool<Frame>::GetInstance().AcquireData(pool_name);
        frame->width_ = width;
        frame->height_ = height;
        frame->bytes_per_pixel_ = bytes_per_pixel;
        frame->stride_ = stride;
        frame->format_ = fmt;
        frame->pool_name_ = pool_name;
        frame->pixels_.assign(static_cast<std::size_t>(stride) * height, std::uint8_t{0});
        return frame;
    }

    [[nodiscard]] std::uint32_t Width() const noexcept {
        return pixels_.empty() ? 0 : width_;
    }
    [[nodiscard]] std::uint32_t Height() const noexcept {
        return pixels_.empty() ? 0 : height_;
    }
    [[nodiscard]] std::uint32_t Stride() const noexcept {
        return pixels_.empty() ? 0 : stride_;
    }
    [[nodiscard]] std::uint32_t BytesPixel() const noexcept {
        return pixels_.empty() ? 0 : bytes_per_pixel_;
    }
    [[nodiscard]] PixelFormat Format() const noexcept { 
        return format_; 
    }
    [[nodiscard]] std::string PoolName() const noexcept {
        return pool_name_;
    }
    [[nodiscard]] std::size_t ByteSize() const noexcept { 
        return pixels_.size(); 
    }
    [[nodiscard]] std::uint8_t* Data() noexcept { 
        return pixels_.data(); 
    }
    [[nodiscard]] const std::uint8_t* Data() const noexcept { 
        return pixels_.data(); 
    }

private:
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    std::uint32_t stride_ = 0;
    std::uint32_t bytes_per_pixel_ = 0;
    std::string pool_name_;
    PixelFormat format_ = PixelFormat::None;

    std::vector<std::uint8_t> pixels_;
};

using FramePtr = std::shared_ptr<const Frame>;

} // namespace ff
