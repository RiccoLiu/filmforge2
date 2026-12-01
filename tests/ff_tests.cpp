
#include "frame.hpp"

#include <iostream>
#include <stdexcept>

namespace {

void Check(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct TestError {};

struct TestData : ShareData {
    TestData() {
        if (fail_construction) {
            throw TestError{};
        }
    }

    void Reset() override {
        if (fail_reset) {
            throw TestError{};
        }
        ShareData::Reset();
    }

    static inline bool fail_construction = false;
    bool fail_reset = false;
};

void TestPoolReuse() {
    auto& pool = ShareDataPool<ff::Frame>::GetInstance();
    auto frame = ff::Frame::Acquire(4, 3, ff::PixelFormat::Mono8);
    auto name = frame->PoolName();
    auto* original = frame.get();
    frame->SetAvailable();
    frame->Data()[0] = 42;

    auto last_owner = frame;
    frame.reset();
    Check(pool.GetFree(name) == 0, "还有持有者时提前回收了帧");
    last_owner.reset();
    Check(pool.GetFree(name) == 1, "最后一个持有者释放后未回收帧");

    auto other = ff::Frame::Acquire(5, 3, ff::PixelFormat::Mono8);
    Check(other.get() != original, "不同名称的子池复用了同一个对象");
    auto reused = ff::Frame::Acquire(4, 3, ff::PixelFormat::Mono8);
    Check(reused.get() == original, "同名子池未复用已回收的帧");
    Check(!reused->IsAvailable() && reused->Data()[0] == 0, "复用的帧保留了旧状态");
    Check(pool.GetAllocated(name) == 1 && pool.GetFree(name) == 0, "复用后的子池统计有误");
}

void TestPoolFailures() {
    auto& pool = ShareDataPool<TestData>::GetInstance();
    const std::string name = "failure";
    TestData::fail_construction = true;
    bool constructor_threw = false;
    try {
        pool.AcquireData(name);
    } catch (const TestError&) {
        constructor_threw = true;
    }
    TestData::fail_construction = false;
    Check(constructor_threw && pool.GetAllocated(name) == 0 && pool.GetFree(name) == 0,
          "构造失败后的子池统计有误");

    auto data = pool.AcquireData(name);
    data->fail_reset = true;
    data.reset();
    Check(pool.GetAllocated(name) == 1 && pool.GetFree(name) == 0, "重置失败的对象被缓存或累计统计有误");

    data = pool.AcquireData(name);
    data.reset();
    Check(pool.GetAllocated(name) == 2 && pool.GetFree(name) == 1, "回收失败后子池未恢复正常使用");
}

} // namespace

int main() {
    try {
        TestPoolReuse();
        TestPoolFailures();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
