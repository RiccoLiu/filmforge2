#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>

namespace common {

enum class QueueStatus {
    Success,
    Closed,
    Full,
    Empty,
    Timeout
};

// Thread-safe FIFO, multiple producers / multiple consumers (MPMC).
// capacity == 0 means unbounded. Close() rejects new items but permits draining.
// The owner must Close(), stop/join all users, then destroy the queue.
template <typename T>
class BlockingQueue {
    static_assert(std::is_move_constructible_v<T> ||
                  std::is_copy_constructible_v<T>,
                  "T must be move-constructible or copy-constructible");
    static_assert(std::is_nothrow_destructible_v<T>,
                  "T must have a non-throwing destructor");

public:
    struct PopResult {
        QueueStatus status;
        std::optional<T> value;

        [[nodiscard]] explicit operator bool() const noexcept {
            return status == QueueStatus::Success;
        }
    };

    explicit BlockingQueue(std::size_t capacity = 0)
        : capacity_(capacity) {}

    ~BlockingQueue() = default;

    BlockingQueue(const BlockingQueue&) = delete;
    BlockingQueue& operator=(const BlockingQueue&) = delete;
    BlockingQueue(BlockingQueue&&) = delete;
    BlockingQueue& operator=(BlockingQueue&&) = delete;

    // Blocking push. Wait for space or closure.
    [[nodiscard]] QueueStatus Push(const T& value) { return Emplace(value); }
    [[nodiscard]] QueueStatus Push(T&& value) { return Emplace(std::move(value)); }

    template <typename... Args>
    [[nodiscard]] QueueStatus Emplace(Args&&... args) {
        std::unique_lock<std::mutex> lock(mutex_);
        not_full_.wait(lock, [this] { return closed_ || !IsFullLocked(); });
        return EmplaceLocked(lock, std::forward<Args>(args)...);
    }

    // Do not wait for space (mutex acquisition may still wait).
    [[nodiscard]] QueueStatus TryPush(const T& value) { return TryEmplace(value); }
    [[nodiscard]] QueueStatus TryPush(T&& value) { return TryEmplace(std::move(value)); }

    template <typename... Args>
    [[nodiscard]] QueueStatus TryEmplace(Args&&... args) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (closed_) return QueueStatus::Closed;
        if (IsFullLocked()) return QueueStatus::Full;
        return EmplaceLocked(lock, std::forward<Args>(args)...);
    }

    // Wait up to the requested duration for space after acquiring the mutex.
    template <typename Rep, typename Period>
    [[nodiscard]] QueueStatus PushFor(
        const std::chrono::duration<Rep, Period>& timeout, const T& value) {
        return EmplaceFor(timeout, value);
    }

    template <typename Rep, typename Period>
    [[nodiscard]] QueueStatus PushFor(
        const std::chrono::duration<Rep, Period>& timeout, T&& value) {
        return EmplaceFor(timeout, std::move(value));
    }

    template <typename Rep, typename Period, typename... Args>
    [[nodiscard]] QueueStatus EmplaceFor(
        const std::chrono::duration<Rep, Period>& timeout, Args&&... args) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!not_full_.wait_for(lock, timeout, [this] {
                return closed_ || !IsFullLocked();
            })) {
            return QueueStatus::Timeout;
        }
        return EmplaceLocked(lock, std::forward<Args>(args)...);
    }

    // Blocking pop. Closed is returned only after all remaining items are taken.
    [[nodiscard]] PopResult Pop() {
        std::unique_lock<std::mutex> lock(mutex_);
        not_empty_.wait(lock, [this] { return closed_ || !queue_.empty(); });
        return PopLocked(lock);
    }

    [[nodiscard]] PopResult TryPop() {
        std::unique_lock<std::mutex> lock(mutex_);
        return PopLocked(lock);
    }

    template <typename Rep, typename Period>
    [[nodiscard]] PopResult PopFor(
        const std::chrono::duration<Rep, Period>& timeout) {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!not_empty_.wait_for(lock, timeout, [this] {
                return closed_ || !queue_.empty();
            })) {
            return {QueueStatus::Timeout, std::nullopt};
        }
        return PopLocked(lock);
    }

    // Irreversible and idempotent. Wake both producers and consumers.
    void Close() {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            closed_ = true;
        }
        not_empty_.notify_all();
        not_full_.notify_all();
    }

    // Discard all currently queued items. Does not close or reopen the queue.
    // Destroy discarded objects outside the mutex; producers may refill meanwhile.
    std::size_t Clear() {
        std::deque<T> discarded;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            discarded.swap(queue_);
        }
        not_full_.notify_all();
        return discarded.size();
    }

    // Observation methods return snapshots, not reservations.
    [[nodiscard]] std::size_t Size() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.size();
    }

    [[nodiscard]] bool Empty() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return queue_.empty();
    }

    [[nodiscard]] bool IsClosed() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return closed_;
    }

    [[nodiscard]] std::size_t Capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool IsBounded() const noexcept { return capacity_ != 0; }

private:
    // All *Locked helpers require mutex_ to be held by the caller.
    [[nodiscard]] bool IsFullLocked() const noexcept {
        return capacity_ != 0 && queue_.size() >= capacity_;
    }

    template <typename... Args>
    QueueStatus EmplaceLocked(std::unique_lock<std::mutex>& lock, Args&&... args) {
        if (closed_) return QueueStatus::Closed;
        try {
            queue_.emplace_back(std::forward<Args>(args)...);
        } catch (...) {
            // A free slot still exists. Pass the wakeup to another producer.
            lock.unlock();
            not_full_.notify_one();
            throw;
        }
        lock.unlock();
        not_empty_.notify_one();
        return QueueStatus::Success;
    }

    // Commit removal only after the return object was constructed successfully.
    // This also avoids losing a wakeup when T's construction throws.
    class PopCommit {
    public:
        PopCommit(BlockingQueue& owner, std::unique_lock<std::mutex>& lock) noexcept
            : owner_(owner), lock_(lock), exceptions_(std::uncaught_exceptions()) {}
        PopCommit(const PopCommit&) = delete;
        PopCommit& operator=(const PopCommit&) = delete;

        ~PopCommit() noexcept {
            const bool success = std::uncaught_exceptions() == exceptions_;
            if (success) owner_.queue_.pop_front();
            lock_.unlock();
            if (success) {
                owner_.not_full_.notify_one();
            } else {
                owner_.not_empty_.notify_one();
            }
        }

    private:
        BlockingQueue& owner_;
        std::unique_lock<std::mutex>& lock_;
        int exceptions_;
    };

    PopResult PopLocked(std::unique_lock<std::mutex>& lock) {
        if (queue_.empty()) {
            return {closed_ ? QueueStatus::Closed : QueueStatus::Empty, std::nullopt};
        }

        PopCommit commit(*this, lock);
        // C++17 guaranteed elision for this prvalue: no extra result move.
        // Prefer copying when moving can throw and a copy is available.
        return {QueueStatus::Success,
                std::optional<T>(std::in_place, std::move_if_noexcept(queue_.front()))};
    }

    const std::size_t capacity_;
    mutable std::mutex mutex_;
    std::condition_variable not_empty_;
    std::condition_variable not_full_;
    std::deque<T> queue_;
    bool closed_ = false;
};

} // namespace common
