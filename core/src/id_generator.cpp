#include "id_generator.h"

namespace ff {

IdGenerator::IdGenerator(std::uint64_t initial) : next_(initial) {}

std::uint64_t IdGenerator::next()
{
    return next_.fetch_add(1, std::memory_order_relaxed);
}

void IdGenerator::reserve(std::uint64_t id)
{
    auto current = next_.load(std::memory_order_relaxed);
    while (current <= id && !next_.compare_exchange_weak(current, id + 1, std::memory_order_relaxed)) {
    }
}

} // namespace cppqt::core
