#pragma once

#include <stdint.h>
#include <atomic>

namespace ff {

class IdGenerator {
public:
    explicit IdGenerator(std::uint64_t initial = 1);
    std::uint64_t next();
    void reserve(std::uint64_t id);

private:
    std::atomic<std::uint64_t> next_;
};

} // namespace ff 