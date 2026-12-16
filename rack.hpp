#pragma once
#include <windows.h>
#include <vector>
#include <deque>
#include <string>
#include <atomic>
#include <algorithm>
#include <memory>

// The application only sees this interface. A backend can be a VST3
// adapter or an in-process C++ effect. Buffers are planar, in place.
struct Effect {
    std::wstring name;
    virtual ~Effect() = default;
    virtual void prepare(double rate) = 0;
    virtual void deactivate() = 0;
    virtual unsigned latency() = 0;
    virtual void show(HWND parent, bool hidden = false) = 0;
    // Only these two methods run on the audio thread.
    virtual void processing(bool on) = 0;
    virtual bool process(float *left, float *right, int frames) = 0;
};
constexpr int maxBlock = 1024;
struct Slot {
    std::shared_ptr<Effect> effect;
    bool bypass = false;
};
struct Rack {
    using Chain = std::vector<std::shared_ptr<Effect>>;
    std::vector<Slot> slots;
    bool bypass = false;
    double rate = 0;
    // One writer (UI), one reader (audio). Snapshots stay alive until
    // the reader acknowledges a newer chain. No audio-thread frees or locks.
    std::deque<std::unique_ptr<Chain>> history;
    std::atomic<Chain *> pending{}, ack{};
    Chain *current = nullptr;
    void collect() {
        auto seen = ack.load();
        if (seen)
            while (!history.empty() && history.front().get() != seen)
                history.pop_front();
    }
    void publish() {
        if (!rate)
            return;
        auto next = std::make_unique<Chain>();
        if (!bypass)
            for (auto &slot : slots)
                if (!slot.bypass)
                    next->push_back(slot.effect);
        history.push_back(std::move(next));
        pending.store(history.back().get());
        collect();
    }
    void append(std::shared_ptr<Effect> e) {
        if (rate)
            e->prepare(rate);
        slots.push_back({std::move(e)});
        publish();
    }
    void prepare(double hz) {
        try {
            for (auto &slot : slots)
                slot.effect->prepare(hz);
            rate = hz;
            publish();
        } catch (...) {
            stop();
            throw;
        }
    }
    // Only after the worker has joined.
    void stop() {
        finish();
        pending = nullptr;
        ack = nullptr;
        history.clear();
        rate = 0;
        for (auto &slot : slots)
            slot.effect->deactivate();
    }
    unsigned long long latency() {
        unsigned long long total = 0;
        if (!bypass)
            for (auto &slot : slots)
                if (!slot.bypass)
                    total += slot.effect->latency();
        return total;
    }
    static bool contains(const Chain *chain, Effect *e) {
        if (chain)
            for (auto &p : *chain)
                if (p.get() == e)
                    return true;
        return false;
    }
    void finish() {
        if (current)
            for (auto &e : *current)
                e->processing(false);
        current = nullptr;
    }
    bool process(float *l, float *r, int n) {
        auto next = pending.load();
        if (current != next) {
            if (current)
                for (auto &e : *current)
                    if (!contains(next, e.get()))
                        e->processing(false);
            if (next)
                for (auto &e : *next)
                    if (!contains(current, e.get()))
                        e->processing(true);
            current = next;
            ack.store(next);
        }
        if (current)
            for (auto &e : *current)
                if (!e->process(l, r, n))
                    return false;
        return true;
    }
};
