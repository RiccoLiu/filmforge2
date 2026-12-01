#ifndef PIPELINE2_SHAREDATA_H
#define PIPELINE2_SHAREDATA_H

#include <chrono>
#include <cstddef>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * ShareData:
        std::shared_ptr<ShareData> data = std::make_shared<MyShareData>();
        // 消费者线程
        void consumer() {
            data->WaitAvailable(0x1); // 阻塞直到数据就绪
            // 使用 data...
        }

        // 生产者线程
        void producer() {
            std::uint32_t need = data->Prepare(0x1); // (1) 原子地声明“我要准备 bit0”
            if (need & 0x1) {                   // (2) 只有第一个调用者返回 true
                LoadData();                     // (3) 安全执行，多生产者只会执行一次
                data->SetAvailable(0x1);        // (4) 发布结果
            }
        }
 */

class ShareData {
public:
    ShareData() :  prepare_(0), available_(0) {}
    virtual ~ShareData() {}

    ShareData(const ShareData&) = delete;
    ShareData& operator=(const ShareData&) = delete;

    // 内存池在最后一个持有者释放后调用。派生类覆写时须调用 ShareData::Reset()。
    virtual void Reset() {
        std::lock_guard<std::mutex> lock(mutex_);
        prepare_ = 0;
        available_ = 0;
    }

    bool IsAvailable(std::uint32_t mask = 0x1) const {
        std::lock_guard<std::mutex> lock(mutex_);
        return  (available_ & mask) == mask;
    }

    void WaitAvailable(std::uint32_t mask = 0x1) {
        std::unique_lock<std::mutex> lock(mutex_);
        condition_.wait(lock, [this, mask] {
            return (available_ & mask) == mask;
        });
    }

    void SetAvailable(std::uint32_t mask = 0x1) {
        bool do_notify = false;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if ((available_ & mask) != mask) {
                available_ |= mask;
                do_notify = true;
            }
        }
        if (do_notify) {
            condition_.notify_all(); // 在锁外通知
        }
    }

    // 返回 prepare_ 在 mask 中未准备的好的 bit位， 同时设置 prepare_ 的 mask 位置
    std::uint32_t Prepare(std::uint32_t mask = 0x1) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::uint32_t ret = 0; // need to wait
        std::uint32_t preparing = prepare_ & mask;
        if(preparing != mask) {
            ret = (~preparing) & mask;
            prepare_ |= mask;
        }
        return ret;
    }

protected:
    mutable std::mutex mutex_;
    std::condition_variable condition_;

    std::uint32_t prepare_;
    std::uint32_t available_;
};

template<typename ShareDataT>
class ShareDataPool {
public:
    static ShareDataPool& GetInstance() {
        static ShareDataPool instance;
        return instance;
    }

    // 按名称获取对应子池中的对象，最后一个持有者释放后尝试归还到原子池。
    std::shared_ptr<ShareDataT> AcquireData(std::string pool_name) {
        auto pool = GetOrCreatePool(std::move(pool_name));
        auto data = pool->Acquire();

        return std::shared_ptr<ShareDataT>(data.release(),
            [weak_pool = std::weak_ptr<SubPool>(pool)](ShareDataT* ptr) noexcept {
                std::unique_ptr<ShareDataT> returning_data(ptr);
                // 程序退出时，借出的对象可能比子池活得更久。
                if (auto owner = weak_pool.lock()) {
                    owner->Recycle(std::move(returning_data));
                }
            });
    }

    // 子池累计创建的对象数，包含之后因回收失败而销毁的对象。
    int GetAllocated(const std::string& pool_name) const {
        if (auto pool = FindPool(pool_name)) {
            std::lock_guard<std::mutex> lock(pool->mutex);
            return pool->allocated;
        }
        return 0;
    }

    // 子池当前缓存的空闲对象数。
    int GetFree(const std::string& pool_name) const {
        if (auto pool = FindPool(pool_name)) {
            std::lock_guard<std::mutex> lock(pool->mutex);
            return static_cast<int>(pool->free_list.size());
        }
        return 0;
    }

private:
    struct SubPool {
        std::unique_ptr<ShareDataT> Acquire() {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (!free_list.empty()) {
                    auto data = std::move(free_list.back());
                    free_list.pop_back();
                    return data;
                }
            }

            auto data = std::make_unique<ShareDataT>();
            std::lock_guard<std::mutex> lock(mutex);
            if (allocated == (std::numeric_limits<int>::max)()) {
                throw std::overflow_error("ShareDataPool allocation count overflow");
            }
            ++allocated;
            return data;
        }

        void Recycle(std::unique_ptr<ShareDataT> data) noexcept {
            try {
                data->Reset();
                std::lock_guard<std::mutex> lock(mutex);
                free_list.push_back(std::move(data));
            } catch (...) {
                // 重置或缓存失败时，由 data 析构对象，异常不传播给 shared_ptr 的调用方。
            }
        }

        std::mutex mutex;
        int allocated = 0;
        std::vector<std::unique_ptr<ShareDataT>> free_list;
    };

    ShareDataPool() = default;
    ~ShareDataPool() = default;
    ShareDataPool(const ShareDataPool&) = delete;
    ShareDataPool& operator=(const ShareDataPool&) = delete;

    std::shared_ptr<SubPool> GetOrCreatePool(std::string pool_name) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = pools_.lower_bound(pool_name);
        if (it != pools_.end() && it->first == pool_name) {
            return it->second;
        }
        return pools_.emplace_hint(it, std::move(pool_name), std::make_shared<SubPool>())->second;
    }

    std::shared_ptr<SubPool> FindPool(const std::string& pool_name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = pools_.find(pool_name);
        return it == pools_.end() ? nullptr : it->second;
    }

    mutable std::mutex mutex_;
    std::map<std::string, std::shared_ptr<SubPool>> pools_;
};

/**
 * ShareDataManager
 */
class ShareDataManager {
public:
    ShareDataManager() {}
    virtual ~ShareDataManager() {}

    bool HasObject(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        bool is_find = false;
        if (auto it = share_data_.find(key); it != share_data_.end()) {
            is_find = true;
        }
        return is_find;
    }

    void AddObject(const std::string& key, std::shared_ptr<ShareData> obj) {
        std::lock_guard<std::mutex> lock(mutex_);
        share_data_[key] = obj;

        condition_.notify_all();
    }

    std::shared_ptr<ShareData> GetObject(const std::string& key, std::chrono::milliseconds timeout = std::chrono::milliseconds(0)) {
        std::unique_lock<std::mutex> lock(mutex_);

        auto it = share_data_.find(key);
        if (it != share_data_.end()) {
            return it->second;
        }

        std::shared_ptr<ShareData> obj = nullptr;
        if (timeout > std::chrono::milliseconds(0)) {
            if (std::cv_status::timeout != condition_.wait_for(lock, timeout)) {
                auto find = share_data_.find(key);
                if (find != share_data_.end()) {
                    obj = find->second;
                }
            } else {
                // LOGW("GetObject: wait obj '%s' timeout", key.c_str());
            }
        }
        return obj;
    }

    void ReleaseObject(const std::string& key) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = share_data_.find(key); it != share_data_.end()) {
            share_data_.erase(it);
        }
    }

    void ClearObject() {
        std::lock_guard<std::mutex> lock(mutex_);
        share_data_.clear();
        condition_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable condition_;
    std::unordered_map<std::string, std::shared_ptr<ShareData>> share_data_;
};

#endif // PIPELINE2_SHAREDATA_H
