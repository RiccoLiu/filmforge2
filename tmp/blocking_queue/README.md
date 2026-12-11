# BlockingQueue<T>

C++17 header-only、MPMC（多生产者、多消费者）线程安全 FIFO 阻塞队列。仅依赖 C++ 标准库，无 Qt/MFC 依赖。

## 使用

```cpp
#include <common/concurrency/blocking_queue.hpp>
#include <thread>
#include <iostream>

int main() {
    common::BlockingQueue<int> queue(32);
    std::thread worker([&] {
        while (auto result = queue.Pop()) {
            std::cout << *result.value << '\n';
        }
    });
    for (int i = 0; i < 100; ++i) {
        if (queue.Push(i) != common::QueueStatus::Success) break;
    }
    queue.Close();
    worker.join();
}
```

## 接口语义

| 操作 | 成功 | 未就绪 | 关闭 |
|---|---|---|---|
| Push / Emplace | Success | 等待空位 | Closed |
| TryPush / TryEmplace | Success | Full | Closed |
| PushFor / EmplaceFor | Success | Timeout | Closed |
| Pop | Success + value | 等待数据 | 排空后 Closed |
| TryPop | Success + value | Empty | 排空后 Closed |
| PopFor | Success + value | Timeout | 排空后 Closed |

- `capacity == 0` 表示无界；有界队列满时默认反压，不自动丢弃数据。
- `Close()` 不可逆，可重复调用；拒绝新数据，保留已有数据供消费者排空，唤醒生产者和消费者。
- `Clear()` 丢弃调用期间在队列中的数据，返回丢弃数量，不改变关闭状态。它不是原子的关闭并清空操作，也不会取消已被取出的任务。
- `Size()` / `Empty()` / `IsClosed()` 是瞬时快照，不可用于保证随后的操作成功。
- Try 操作不等待数据或空间，但仍可能等待互斥锁；For 的等待时长不是硬实时截止时间，不包含初始锁获取，也无法限制 T 构造耗时。
- FIFO 保证的是元素取出次序，并不保证多个消费者完成处理的次序，也不保证等待线程的公平性。
- T 无需默认构造或赋值；应可移动构造或可拷贝构造，析构必须不抛异常。推荐 noexcept 移动构造。
- 元素构造抛异常时，Push/Emplace 传播异常，不插入新元素；Pop 构造返回值失败时不删除队首。如果只有可能抛异常的移动构造，移动失败后队首值可能已经变化。非 Success 状态不会移动传入的右值；构造抛异常的情况不保证传入对象未改变。
- 元素在队列内部的构造、移动/拷贝、队首析构均在锁内执行；不要从这些操作重入本队列。Clear 的元素析构在锁外执行。
- 队列不管理使用它的线程。销毁前先 Close，再确保所有访问者已经退出（例如 join），最后销毁队列。不要将析构当作停止线程的方式。
- 组件只保护容器内部状态，不负责保护已出队对象或智能指针所指向的共享对象。

## 构建和测试

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

使用 CMake 集成：`add_subdirectory(blocking_queue)`，再 `target_link_libraries(your_target PRIVATE common::blocking_queue)`。也可以直接将 `include` 加入项目头文件路径。

测试涵盖 FIFO/Close、超时、仅移动类型、生产/消费阻塞、关闭唤醒所有等待者、清空、异常与类型约束、4 生产者/4 消费者传递 12000 个元素不丢失或重复。已在 Linux GCC 14.2 C++17 环境验证，尚未在 Windows/MSVC 实机验证，不宣称满足硬实时或无锁要求。
