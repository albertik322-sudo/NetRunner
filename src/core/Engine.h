// Engine.h -- событийный движок симуляции: виртуальное время, очередь событий.
// События идут строго в порядке (время, порядковый номер) — как в реальных
// сетевых симуляторах (ns-3, OMNeT++). Ничего не читает реальные часы.
#pragma once
#include "Types.h"
#include <queue>
#include <algorithm>
#include <limits>
#include <functional>
#include <vector>

namespace net {

struct Event {
    Ns time;
    uint64_t seq;
    uint32_t epoch;          // поколение — для отмены устаревших таймеров
    const uint32_t* epochRef; // сравниваем с актуальным поколением владельца
    const void* owner;
    std::function<void()> fn;
};

struct EvCmp {
    bool operator()(const Event& a, const Event& b) const {
        if (a.time != b.time) return a.time > b.time;
        return a.seq > b.seq;
    }
};

class Engine {
public:
    Ns now() const { return now_; }
    uint64_t steps() const { return steps_; }

    // запланировать событие через delay наносекунд
    void schedule(Ns delay, std::function<void()> fn) {
        scheduleFor(nullptr,delay,std::move(fn));
    }
    void scheduleFor(const void* owner,Ns delay,std::function<void()> fn) {
        push(Event{now_ + delay,seq_++,0,nullptr,owner,std::move(fn)});
    }
    // Called before destroying the owner or its epoch counters.
    void cancel(const void* owner) {
        auto end=std::remove_if(queue_.begin(),queue_.end(),[owner](const Event& ev){return ev.owner==owner;});
        if(end!=queue_.end()){
            queue_.erase(end,queue_.end());
            std::make_heap(queue_.begin(),queue_.end(),EvCmp{});
        }
    }

    // таймер с поколением: если *epochRef к моменту срабатывания изменился — событие мертво
    void scheduleWithEpoch(Ns delay, const uint32_t* epochRef, uint32_t epoch, std::function<void()> fn) {
        scheduleEpochFor(nullptr,delay,epochRef,epoch,std::move(fn));
    }
    void scheduleEpochFor(const void* owner,Ns delay,const uint32_t* epochRef,uint32_t epoch,std::function<void()> fn) {
        push(Event{now_ + delay,seq_++,epoch,epochRef,owner,std::move(fn)});
    }

    // выполнить одно событие; false — очередь пуста
    bool step(Ns deadline = std::numeric_limits<Ns>::max()) {
        while (!queue_.empty() && queue_.front().time <= deadline) {
            std::pop_heap(queue_.begin(),queue_.end(),EvCmp{});
            Event ev = std::move(queue_.back());
            queue_.pop_back();
            // устаревший таймер — пропускаем
            if (ev.epochRef && *ev.epochRef != ev.epoch) continue;
            now_ = ev.time;
            steps_++;
            ev.fn();
            return true;
        }
        return false;
    }

    // выполнить все события до момента t включительно
    bool runUntil(Ns t, uint64_t budget = std::numeric_limits<uint64_t>::max()) {
        while (!queue_.empty() && queue_.front().time <= t) {
            if (!budget--) return false;
            if (!step(t)) break;
        }
        if (now_ < t) now_ = t;
        return true;
    }

    // крутить, пока события не кончатся (с пределом от зацикливания)
    void runIdle(uint64_t budget = 1'000'000) {
        while (budget-- && step()) {}
    }

    bool pending() const { return !queue_.empty(); }
    size_t queued() const { return queue_.size(); }
    Ns nextTime() const { return queue_.empty() ? 0 : queue_.front().time; }

private:
    // Move the event out after pop_heap: copying std::function would duplicate captured frames.
    std::vector<Event> queue_;
    void push(Event ev){
        queue_.push_back(std::move(ev));
        std::push_heap(queue_.begin(),queue_.end(),EvCmp{});
    }
    Ns now_ = 0;
    uint64_t seq_ = 0;
    uint64_t steps_ = 0;
};

} // namespace net
