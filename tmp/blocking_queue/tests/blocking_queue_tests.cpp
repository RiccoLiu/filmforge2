#include <common/concurrency/blocking_queue.hpp>

#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

using common::BlockingQueue;
using common::QueueStatus;
using namespace std::chrono_literals;

#define CHECK(expr) do { \
    if (!(expr)) { \
        std::cerr << __FILE__ << ':' << __LINE__ << ": " << #expr << '\n'; \
        std::abort(); \
    } \
} while (false)

void TestFifoAndClose() {
    BlockingQueue<int> q(2);
    CHECK(q.Capacity() == 2 && q.IsBounded());
    CHECK(q.Empty());
    CHECK(q.TryPop().status == QueueStatus::Empty);
    CHECK(q.Push(1) == QueueStatus::Success);
    CHECK(q.Emplace(2) == QueueStatus::Success);
    CHECK(q.Size() == 2);
    CHECK(q.TryPush(3) == QueueStatus::Full);
    q.Close();
    q.Close();
    CHECK(q.IsClosed());
    CHECK(q.Push(3) == QueueStatus::Closed);
    CHECK(q.TryPush(3) == QueueStatus::Closed);
    CHECK(q.PushFor(0ms, 3) == QueueStatus::Closed);
    CHECK(q.Pop().value.value() == 1);
    CHECK(q.TryPop().value.value() == 2);
    CHECK(q.Pop().status == QueueStatus::Closed);
    CHECK(q.TryPop().status == QueueStatus::Closed);
    CHECK(q.PopFor(0ms).status == QueueStatus::Closed);
}

void TestTimeouts() {
    BlockingQueue<int> q(1);
    CHECK(q.PopFor(10ms).status == QueueStatus::Timeout);
    CHECK(q.PopFor(0ms).status == QueueStatus::Timeout);
    CHECK(q.PushFor(0ms, 1) == QueueStatus::Success);
    CHECK(q.EmplaceFor(10ms, 2) == QueueStatus::Timeout);
    CHECK(q.PushFor(-1ms, 2) == QueueStatus::Timeout);
    CHECK(q.PopFor(0ms).value.value() == 1);
}

void TestMoveOnlyAndUnbounded() {
    BlockingQueue<std::unique_ptr<int>> q;
    CHECK(q.Capacity() == 0 && !q.IsBounded());
    auto p = std::make_unique<int>(42);
    CHECK(q.Push(std::move(p)) == QueueStatus::Success);
    CHECK(!p);
    auto result = q.Pop();
    CHECK(result && **result.value == 42);
    BlockingQueue<std::unique_ptr<int>> bounded(1);
    CHECK(bounded.Emplace(std::make_unique<int>(1)) == QueueStatus::Success);
    auto rejected = std::make_unique<int>(2);
    CHECK(bounded.TryPush(std::move(rejected)) == QueueStatus::Full);
    CHECK(rejected && *rejected == 2);
    CHECK(bounded.PushFor(0ms, std::move(rejected)) == QueueStatus::Timeout);
    CHECK(rejected && *rejected == 2);
    bounded.Close();
    CHECK(bounded.Push(std::move(rejected)) == QueueStatus::Closed);
    CHECK(rejected && *rejected == 2);
}

void TestBlockedProducerAndConsumer() {
    BlockingQueue<int> q(1);
    CHECK(q.Push(1) == QueueStatus::Success);
    std::promise<void> started;
    auto producer = std::async(std::launch::async, [&] {
        started.set_value();
        return q.Push(2);
    });
    started.get_future().wait();
    CHECK(producer.wait_for(20ms) == std::future_status::timeout);
    CHECK(q.Pop().value.value() == 1);
    CHECK(producer.get() == QueueStatus::Success);
    CHECK(q.Pop().value.value() == 2);

    std::promise<void> reader_started;
    auto consumer = std::async(std::launch::async, [&] {
        reader_started.set_value();
        return q.Pop();
    });
    reader_started.get_future().wait();
    CHECK(consumer.wait_for(20ms) == std::future_status::timeout);
    CHECK(q.Push(3) == QueueStatus::Success);
    CHECK(consumer.get().value.value() == 3);
}

void TestCloseWakesAll() {
    BlockingQueue<int> empty(1), full(1);
    CHECK(full.Push(1) == QueueStatus::Success);
    std::array<std::future<BlockingQueue<int>::PopResult>, 4> consumers;
    std::array<std::future<QueueStatus>, 4> producers;
    for (auto& f : consumers) {
        f = std::async(std::launch::async, [&] { return empty.Pop(); });
    }
    for (auto& f : producers) {
        f = std::async(std::launch::async, [&] { return full.Push(2); });
    }
    for (auto& f : consumers) CHECK(f.wait_for(10ms) == std::future_status::timeout);
    for (auto& f : producers) CHECK(f.wait_for(10ms) == std::future_status::timeout);
    empty.Close();
    full.Close();
    for (auto& f : consumers) CHECK(f.get().status == QueueStatus::Closed);
    for (auto& f : producers) CHECK(f.get() == QueueStatus::Closed);
    CHECK(full.Pop().value.value() == 1);
    CHECK(full.Pop().status == QueueStatus::Closed);
}

void TestClear() {
    BlockingQueue<int> q(2);
    CHECK(q.Push(1) == QueueStatus::Success);
    CHECK(q.Push(2) == QueueStatus::Success);
    auto producer = std::async(std::launch::async, [&] { return q.Push(3); });
    CHECK(producer.wait_for(20ms) == std::future_status::timeout);
    CHECK(q.Clear() == 2);
    CHECK(producer.get() == QueueStatus::Success);
    CHECK(q.Pop().value.value() == 3);
    CHECK(q.Clear() == 0 && q.Empty());
    CHECK(!q.IsClosed());
    CHECK(q.Push(4) == QueueStatus::Success);
    q.Close();
    CHECK(q.Clear() == 1);
    CHECK(q.Pop().status == QueueStatus::Closed);
}

struct NonDefault {
    explicit NonDefault(int x) : value(x) {}
    NonDefault(const NonDefault&) = default;
    NonDefault(NonDefault&&) = delete;
    NonDefault& operator=(const NonDefault&) = delete;
    int value;
};

struct ThrowingValue {
    static bool fail_copy;
    explicit ThrowingValue(int x) : value(x) {
        if (x < 0) throw std::runtime_error("construction failed");
    }
    ThrowingValue(const ThrowingValue& other) : value(other.value) {
        if (fail_copy) throw std::runtime_error("copy failed");
    }
    ThrowingValue(ThrowingValue&& other) noexcept(false) : value(other.value) {
        throw std::runtime_error("move must not be selected");
    }
    int value;
};
bool ThrowingValue::fail_copy = false;

struct ThrowingMoveOnly {
    explicit ThrowingMoveOnly(int x) : value(x) {}
    ThrowingMoveOnly(const ThrowingMoveOnly&) = delete;
    ThrowingMoveOnly(ThrowingMoveOnly&& other) : value(other.value) {
        if (other.value == 5) {
            other.value = -1;
            throw std::runtime_error("move failed after modifying source");
        }
    }
    int value;
};

void TestTypeRequirementsAndExceptions() {
    BlockingQueue<NonDefault> copy_only;
    CHECK(copy_only.Emplace(7) == QueueStatus::Success);
    CHECK(copy_only.Pop().value->value == 7);

    BlockingQueue<ThrowingValue> q(1);
    try {
        (void)q.Emplace(-1);
        CHECK(false);
    } catch (const std::runtime_error&) {}
    CHECK(q.Empty());
    CHECK(q.Emplace(42) == QueueStatus::Success);
    ThrowingValue::fail_copy = true;
    try {
        (void)q.Pop();
        CHECK(false);
    } catch (const std::runtime_error&) {}
    CHECK(q.Size() == 1);
    ThrowingValue::fail_copy = false;
    CHECK(q.Pop().value->value == 42);
    CHECK(q.Empty());

    BlockingQueue<ThrowingMoveOnly> move_only;
    CHECK(move_only.Emplace(5) == QueueStatus::Success);
    try {
        (void)move_only.Pop();
        CHECK(false);
    } catch (const std::runtime_error&) {}
    CHECK(move_only.Size() == 1);
    CHECK(move_only.Pop().value->value == -1); // structural, not value, guarantee
}

void TestMPMC() {
    constexpr int producer_count = 4;
    constexpr int consumer_count = 4;
    constexpr int per_producer = 3000;
    constexpr int total = producer_count * per_producer;
    BlockingQueue<int> q(32);
    std::vector<std::atomic<int>> seen(total);
    for (auto& count : seen) count.store(0);
    std::vector<std::thread> producers, consumers;
    for (int c = 0; c < consumer_count; ++c) {
        consumers.emplace_back([&] {
            for (;;) {
                auto result = q.Pop();
                if (result.status == QueueStatus::Closed) break;
                CHECK(result && result.value);
                const int id = *result.value;
                CHECK(id >= 0 && id < total);
                seen[id].fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (int p = 0; p < producer_count; ++p) {
        producers.emplace_back([&, p] {
            for (int i = 0; i < per_producer; ++i) {
                CHECK(q.Push(p * per_producer + i) == QueueStatus::Success);
            }
        });
    }
    for (auto& t : producers) t.join();
    q.Close();
    for (auto& t : consumers) t.join();
    CHECK(q.Empty());
    for (auto& count : seen) CHECK(count.load() == 1);
}

int main() {
    TestFifoAndClose();
    TestTimeouts();
    TestMoveOnlyAndUnbounded();
    TestBlockedProducerAndConsumer();
    TestCloseWakesAll();
    TestClear();
    TestTypeRequirementsAndExceptions();
    TestMPMC();
    std::cout << "All 8 test groups passed.\n";
}
