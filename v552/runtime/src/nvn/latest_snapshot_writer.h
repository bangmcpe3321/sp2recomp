// One in-flight write and one replaceable pending snapshot. The worker owns its
// copies and never accesses renderer state or calls Vulkan.
#pragma once
#include <condition_variable>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <thread>
namespace nx::nvn {
template<class Snapshot> class LatestSnapshotWriter {
    std::mutex mutex_;
    std::condition_variable ready_, idle_;
    std::optional<Snapshot> pending_;
    std::function<void(Snapshot)> write_;
    bool active_=false,stop_=false,failed_=false;
    std::thread worker_;
    void run(){
        std::unique_lock lock(mutex_);
        for(;;){
            ready_.wait(lock,[&]{return stop_||pending_.has_value();});
            if(!pending_&&stop_)return;
            auto value=std::move(*pending_);pending_.reset();active_=true;
            lock.unlock();bool failed=false;
            try{write_(std::move(value));}catch(...){failed=true;}
            lock.lock();failed_|=failed;active_=false;idle_.notify_all();
        }
    }
public:
    explicit LatestSnapshotWriter(std::function<void(Snapshot)> write):write_(std::move(write)),worker_([this]{run();}){}
    ~LatestSnapshotWriter(){
        {std::lock_guard lock(mutex_);stop_=true;}ready_.notify_one();worker_.join();
    }
    void submit(Snapshot snapshot){
        {std::lock_guard lock(mutex_);pending_=std::move(snapshot);}ready_.notify_one();
    }
    bool flush(){
        std::unique_lock lock(mutex_);idle_.wait(lock,[&]{return !active_&&!pending_;});return !failed_;
    }
};
}
