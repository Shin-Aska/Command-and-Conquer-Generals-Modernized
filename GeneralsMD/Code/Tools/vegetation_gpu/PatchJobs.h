#pragma once
#include "Grass.h"
#include <SDL3/SDL_timer.h>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <thread>

namespace veg {
// A bounded parallel for over immutable scene data. All jobs join at the batch
// boundary. Only the owner installs results and touches the renderer or caches.
class PatchJobs {
public:
    struct Request { unsigned id; bool field; };
    // Bound simultaneous mesh allocations even when looking along the horizon.
    static constexpr unsigned Batch=32;

    explicit PatchJobs(const Scene& scene,unsigned lanes) : source(scene),
        width(std::clamp(lanes ? lanes : std::thread::hardware_concurrency()/2,1u,4u)) {}
    PatchJobs(const PatchJobs&)=delete;
    PatchJobs& operator=(const PatchJobs&)=delete;
    ~PatchJobs() {
        {
            std::lock_guard<std::mutex> guard(lock);
            stop=true;
        }
        start.notify_all();
        for(auto& t:helpers) t.join();
    }

    // The first tasks (one per missing layer) always make progress. Remaining
    // tasks stop being claimed when the shared generation budget expires.
    unsigned run(const Request* work,unsigned count,float density,bool contacts,
                 uint64_t until,unsigned minimum,Foliage tier) {
        count=std::min(count,Batch);
        if(!count) return 0;
        // One tuft mesh can approach 1 MiB. Do not gather an entire batch
        // of those when looking at a distant view or crossing a map edge.
        for(unsigned i=0,fields=0;i<count;++i) if(work[i].field && ++fields>8) {
            count=i;
            break;
        }
        if(count>1 && helpers.empty()) {
            for(unsigned i=1;i<width;++i) helpers.emplace_back([this]{worker();});
        }
        requests=work;
        size=count;
        fraction=density;
        shadows=contacts;
        foliage=tier;
        deadline=until;
        required=minimum;
        next=0;
        const bool parallel=count>1 && !helpers.empty();
        if(parallel) {
            {
                std::lock_guard<std::mutex> guard(lock);
                active=unsigned(helpers.size());
                ++epoch;
            }
            start.notify_all();
        }
        process();
        if(parallel) {
            std::unique_lock<std::mutex> guard(lock);
            done.wait(guard,[this]{return active==0;});
        }
        const unsigned filled=std::min(count,next.load());
        for(unsigned i=0;i<filled;++i)
            if(errors[i]) std::rethrow_exception(errors[i]);
        return filled;
    }
    PatchData take(unsigned index) {return std::move(results[index]);}
    unsigned lanes() const {return width;}

private:
    const Scene& source;
    const unsigned width;
    std::vector<std::thread> helpers;
    std::mutex lock;
    std::condition_variable start,done;
    bool stop=false;
    unsigned epoch=0,active=0;
    std::array<PatchData,Batch> results;
    std::array<std::exception_ptr,Batch> errors;
    const Request* requests=nullptr;
    unsigned size=0,required=0;
    float fraction=0;
    bool shadows=false;
    Foliage foliage=Foliage::Base;
    uint64_t deadline=0;
    std::atomic<unsigned> next{0};

    void worker() {
        unsigned seen=0;
        std::unique_lock<std::mutex> guard(lock);
        for(;;) {
            start.wait(guard,[&]{return stop || seen!=epoch;});
            if(stop) return;
            seen=epoch;
            guard.unlock();
            process();
            guard.lock();
            if(--active==0) done.notify_one();
        }
    }
    void process() {
        for(;;) {
            if(deadline && next.load(std::memory_order_relaxed)>=required && SDL_GetTicksNS()>=deadline) break;
            const auto i=next.fetch_add(1,std::memory_order_relaxed);
            if(i>=size) break;
            const auto job=requests[i];
            try {
                const auto& patch=(job.field?source.field:source.curved)[job.id];
                results[i]=makeGrass(source,patch,job.field,false,job.field?1.f:fraction,!job.field && shadows,foliage);
            } catch(...) {
                errors[i]=std::current_exception();
            }
        }
    }
};
} // namespace veg
