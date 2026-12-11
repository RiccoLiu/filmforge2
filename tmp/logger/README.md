# Common Logger — C++17 通用日志组件

## 1. 定位

同步/异步、多线程、多个输出目标、可扩展的基础日志库。仅依赖 C++17 标准库和本工程附带的 `common::BlockingQueue`（复用之前的实现，未修改）。没有 Qt、MFC、Boost 或第三方格式化库依赖。

- `Logger`：控制生命周期、等级过滤、任务派发、统计信息。
- `ISink`：输出抽象；现有 `ConsoleSink` 和 `FileSink`，可以增加 UI、网络、JSON 等实现。
- `LogRecord`：拥有文本的日志数据对象，记录调用线程和采集时刻。
- `FormatRecord`：默认单行文本格式，UTC 时间戳（毫秒），保留 UTF-8 字节，转义 ASCII 控制字符。
- `BlockingQueue`：异步模式的有界 FIFO 队列，单个后台线程按入队顺序处理记录和 Flush 请求。

```text
  Producer A       Producer B        Producer C
       |                |                 |
       +----------------+-----------------+
                        v
               Logger::Log / filter
                  /             \
            Sync /               \ Async
                v                 v
        dispatch mutex       BlockingQueue<WorkItem>
                |                 |
                |          single worker thread
                +--------+--------+
                         v
                  dispatch to ISink
                  /       |       \
             Console     File     Custom
```

## 2. 目录结构与构建

```text
logger/
├── CMakeLists.txt
├── README.md
├── include/common/
│   ├── concurrency/blocking_queue.hpp
│   └── log/
│       ├── logger.hpp
│       └── sinks.hpp
├── src/
│   ├── logger.cpp
│   ├── formatter.cpp
│   └── sinks.cpp
├── examples/logger_demo.cpp
└── tests/logger_tests.cpp
```

```sh
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Visual Studio: 可通过 CMake 打开目录，也可用 `cmake -S . -B build -A x64`（已安装 Visual Studio 生成器时）。非 CMake 的 MFC 项目可以加入三个 `.cpp`，设置 include 路径为 `logger/include`、启用 C++17，或者使用相同架构、运行库和编译配置构建静态库再链接。

集成到上层 CMake 工程：

```cmake
add_subdirectory(logger)
target_link_libraries(MyApplication PRIVATE common::logger)
```

作为子工程时默认不构建测试和示例，可开启 `COMMON_LOGGER_BUILD_TESTS` / `COMMON_LOGGER_BUILD_EXAMPLES`。若 Common 工程已有同一个 BlockingQueue 头文件，保留一份统一实现，避免出现不同版本的同名模板定义。

## 3. 快速使用

```cpp
#include "common/log/logger.hpp"
#include "common/log/sinks.hpp"

using namespace common::log;

int main() {
    LoggerOptions options;
    options.mode = LogMode::Async;
    options.min_level = LogLevel::Debug;
    options.queue_capacity = 1024;
    options.overflow = OverflowPolicy::Block;

    Logger logger(options, {
        {std::make_shared<ConsoleSink>(), LogLevel::Info},
        {std::make_shared<FileSink>("logs/app.log"), LogLevel::Debug}
    });

    logger.Log(LogLevel::Info, "Scan started", "scanner", COMMON_LOG_SOURCE);
    logger.Log(LogLevel::Debug, "Frame id=42", "camera", COMMON_LOG_SOURCE);

    auto status = logger.Shutdown();
    auto stats = logger.GetStats();
    return status == FlushStatus::Flushed && stats.sink_write_errors == 0 ? 0 : 1;
}
```

`FileSink` 默认追加写入并自动创建父目录。`FileMode::Truncate` 可显式覆盖旧文件。相对路径相对于进程当前工作目录；部署 Windows 桌面程序时建议传入用户可写的绝对路径，不要假定 Program Files 可写。默认 `ConsoleSink` 使用 `std::clog`（通常是标准错误流），GUI 应用未连接控制台时可能不可见。

默认文本格式示例（假设时间与线程编号）：

```text
[2026-12-11T09:42:00.123Z] [INFO] [tid=1234] [scanner] [main.cpp:24 main] Scan started
```

`COMMON_LOG_SOURCE` 是 C++17 的调用位置宏，只采集 `__FILE__`、`__LINE__`、`__func__`；也可不传该参数。文件路径可能暴露构建机目录，不适合外发时可不采集或传入自行处理后的 SourceLocation。消息建议采用 UTF-8；Windows 控制台能否正确显示取决于终端代码页和编码设置。日志库不负责脱敏。

## 4. API 契约

`LoggerOptions` 默认异步、Info、容量 4096、Block；异步容量必须大于 0。同步模式忽略容量和溢出策略。构造时至少提供一个非空 Sink，并验证模式与等级。配置错误抛 `std::invalid_argument`；文件创建错误、内存分配、线程创建等系统错误按 C++ 异常传播。

| API | 语义 |
|---|---|
| `Log(level, message, category, source)` | 同步派发或异步入队。立即复制启用的记录的文本，不长期保存 string_view。 |
| `IsEnabled(level)` | 仅检查全局等级，不表示队列有空间、日志器开放或某个 Sink 会输出。 |
| `SetLevel(level)` / `GetLevel()` | 原子操作；等级在提交前判断一次，已经入队的日志不受后续修改影响。 |
| `Flush()` | 同步模式下串行刷新；异步模式发送 FIFO 屏障，等待之前入队的记录派发完成后刷新所有 Sink。 |
| `Shutdown()` | 不可逆、可重复、允许并发调用。关闭入队、排空、刷新、join；重复调用返回第一次关闭结果。 |
| `IsClosed()` | 查询是否停止接受记录；异步模式为真不代表已排空。 |
| `GetStats()` | 返回各计数器的独立快照，并发时不保证同一时刻一致。 |

日志等级 `Trace < Debug < Info < Warn < Error < Critical < Off`；`Off` 只能作为过滤阈值使用，不能作为消息等级。全局等级过滤发生在入队前，Sink 等级过滤发生在派发时；Sink 配置在构造后不可变。

### LogStatus

| 状态 | 含义 |
|---|---|
| Accepted | 同步已尝试派发 / 异步已成功入队。不保证每个 Sink 都写入成功。 |
| Filtered | 低于全局等级。即使已经关闭，低等级记录仍会返回 Filtered（快速过滤优先）。 |
| Dropped | DropNewest 模式且队列满，未接受此记录。 |
| Closed | 通过等级过滤，但日志器已关闭，未接受此记录。 |
| Reentrant | 当前线程正在执行该 Logger 的 Sink，拒绝递归调用。 |

`Log()` 不声明 noexcept：调用前的字符串构造、记录分配或系统同步错误仍可能抛出；Sink 的 Write/Flush 异常则由 Logger 捕获。对于错误处理路径，可由调用方视场景捕获 Log 的异常。调用者必须保证传入 string_view 对应的数据在 Log 调用期间有效、没有并发修改。

### FlushStatus

| 状态 | 含义 |
|---|---|
| Flushed | 本次所有 Sink 的 Flush 未抛异常。 |
| SinkError | 本次至少一个 Sink 的 Flush 抛异常；其他 Sink 仍会被尝试。 |
| Closed | Flush 尚未进入队列或同步派发区，Logger 已关闭。 |
| Reentrant | 同一线程的 Sink 内禁止再次 Flush 或 Shutdown 此 Logger。 |

`Flushed` 不代表历史 Write 均成功，也不代表操作系统已经物理写入磁盘。使用 `sink_write_errors` 监控之前的写入失败。标准流的 flush 不是 fsync / FlushFileBuffers。

并发调用中，Flush 屏障覆盖它之前**实际入队**的记录，不覆盖尚未入队的生产者。正在关闭时，已经入队的 Flush 会被处理并完成；未入队的 Flush 可能返回 Closed。Shutdown 执行一次最终 Flush。

### 溢出策略

| 策略 | 队列满时 | 用途 |
|---|---|---|
| Block（默认） | 等待空位或关闭 | 重视日志完整性，允许反压 |
| DropNewest | 立即拒绝新记录，统计 dropped | 延迟敏感的采集/UI 线程 |

DropNewest 对所有日志等级生效，包括 Critical；不保证调用完全不阻塞（仍要获取互斥锁并分配/复制文本）。Flush 请求永不按 DropNewest 丢弃，因此 Flush 仍可能阻塞。容量按排队条目计数，不包含正在处理的一项，也不是内存字节上限；超大日志和并发生产者可额外占用内存。队列 FIFO 按成功入队顺序而非采集时间排序；并发调用不承诺公平性。

## 5. 自定义 Sink

```cpp
class MySink : public common::log::ISink {
public:
    void Write(const common::log::LogRecord& record) override {
        // 实现自己的输出。异步转发必须复制 record，不能保存引用。
        SendText(common::log::FormatRecord(record));
    }
    void Flush() override {
        // 刷新本 Sink 的缓冲区。发生错误时抛出异常。
    }
};
```

单个 Logger 内部串行执行 Sink；异步模式下 Write/Flush 在工作线程执行，同步模式下在调用线程执行。如果一个 Sink 被多个 Logger 共享，自定义 Sink 自行处理线程安全。自带的两个 Sink 有各自的互斥锁；同一底层流或文件不要通过不同 Sink 实例并发写入。

Qt/MFC UI Sink 应通过 queued signal / PostMessage 等方式把自有数据交给 UI 线程；不要直接跨线程操作控件，也不要在 Sink 内同步等待正在 Flush/Shutdown 的 UI 线程。禁止从 Sink 中销毁自己的 Logger，或建立跨线程、跨 Logger 的循环等待。实现检测同一线程上对同一个 Logger 的递归派发，但无法检测任意线程间死锁。

## 6. 线程与生命周期

```text
停止外部业务线程（或先 Shutdown 解除阻塞）
     -> 等所有 Logger 使用者结束
     -> Shutdown（若尚未调用）
     -> 检查 FlushStatus 和 LoggerStats
     -> 销毁 Logger
```

若希望处理所有业务日志，应先停止并 join 生产者，再 Shutdown。若需要立即拒绝新日志并解除等待，可以先 Shutdown，再 join 外部线程，然后销毁 Logger。Shutdown 不是析构，也不等待所有外部调用者；它只等待自己的后台线程。默认析构会执行 Shutdown，但不能报告最终错误，不建议仅依赖析构判断写入状态。Sink 可能由外部 shared_ptr 持有，Shutdown 不保证释放文件句柄；文件最终在 FileSink 析构时关闭。

`LoggerStats` 统计：accepted、filtered、dropped、rejected_closed、rejected_reentrant、dispatched、sink_write_errors、sink_flush_errors。错误计数按单次 Sink 调用计数，非按记录计数。`dispatched` 表示一条记录完成派发尝试，不代表实际写入或至少一个 Sink 匹配。并发过程中 dispatched 可能暂时大于 accepted（后台线程可能先处理完）；所有外部调用者结束并 Shutdown 后，两者应相等。异常抛到调用者的记录不计为上述正常状态。当前版本仅统计错误次数，不保留具体异常内容，也不自动重试；应用可定期检查统计信息并发出独立告警。

## 7. 实现边界

- 不支持文件轮转、自动定时 Flush、按等级保留队列空间、运行时动态增删 Sink、网络 Sink 或格式化参数模板；可以在接口稳定后分别扩展。
- 默认仅在显式 Flush 或 Shutdown 时要求各 Sink 刷新；输出流也可能自行刷新。异常退出、断电、进程被强制终止可能丢失尚未落盘的记录。
- 单工作线程保证单个 Logger 派发顺序，但慢 Sink 会影响其他 Sink。自定义 Sink 若永久阻塞，Flush、Block 模式的 Log 或 Shutdown 也可能无限等待；本版本不强制中断用户代码。
- Sink 异常隔离不意味着所有系统资源故障都可恢复；不适用于信号处理器、崩溃处理器或硬实时路径。
- PImpl 隐藏队列、线程、统计实现，保持头文件清晰；当前 CMake 产物是静态库，未提供跨 DLL ABI 稳定性保证。

## 8. 测试

测试程序使用独立 CHECK（Release 下也有效），覆盖：参数验证；同步等级过滤和关闭；异步数据所有权和 Flush；队列满时丢弃/阻塞；并发 Shutdown 唤醒等待者；Sink 异常隔离；递归调用防护；6 个生产者共 6000 条记录的完整性及单生产者顺序；文件追加、覆盖、目录创建、失败路径、析构排空；UTC 时间戳与控制字符转义。

测试通过不等同于形式化无死锁证明或生产压力验证。详见源码及随包测试记录。
