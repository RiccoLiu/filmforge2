#ifndef PIPELINE2_SHAREDATA_H
#define PIPELINE2_SHAREDATA_H

#include <chrono>
#include <cstddef>
#include <condition_variable>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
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
    static ShareDataPool<ShareDataT> &GetInstance() {
        static ShareDataPool<ShareDataT> theInstance;
        return theInstance;
    }

    // 按 pool_name 到对应的子池取内存：同一 pool_name 共享同一个子池，
    // 不同 pool_name 相互独立。对象在最后一个持有者释放后归还到取自的那个子池。
    std::shared_ptr<ShareDataT> AcquireData(std::string pool_name) {
        std::lock_guard<std::mutex> lock(mutex_);

        std::shared_ptr<ShareDataT> data = nullptr;
        auto& free_list = free_array_[pool_name];
        if (!free_list.empty()) {
            data = free_list.back();
            free_list.pop_back();
        } else {
            ++allocated_[pool_name];
            data = std::make_shared<ShareDataT>();
        }

        // 创建带自定义删除器的控制块：释放时按来源 pool_name 归还到对应子池
        auto recycler = std::shared_ptr<void>(
            nullptr,
            [this, pool_name = std::move(pool_name), data](void*) {
                this->ReleaseData(data, pool_name);
            }
        );
        return std::shared_ptr<ShareDataT>(recycler, data.get());
    }

    // pool_name 子池累计创建的对象数（只增不减，在用数 = allocated - free）。
    int GetAllocated(const std::string& pool_name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = allocated_.find(pool_name); it != allocated_.end()) {
            return it->second;
        }
        return 0;
    }

    // pool_name 子池当前缓存（空闲）的对象数。
    int GetFree(const std::string& pool_name) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (auto it = free_array_.find(pool_name); it != free_array_.end()) {
            return static_cast<int>(it->second.size());
        }
        return 0;
    }

private:
    ShareDataPool() {}
    ~ShareDataPool() {}
    ShareDataPool(const ShareDataPool&) = delete;
    ShareDataPool& operator=(const ShareDataPool&) = delete;

    void ReleaseData(std::shared_ptr<ShareDataT> data, const std::string& pool_name) {
        data->Reset(); // 清除之前的状态
        std::lock_guard<std::mutex> lock(mutex_);
        free_array_[pool_name].push_back(std::move(data));
    }

    mutable std::mutex mutex_;
    std::map<std::string, int> allocated_;
    std::map<std::string, std::vector<std::shared_ptr<ShareDataT>>> free_array_;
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
