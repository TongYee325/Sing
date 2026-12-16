#pragma once
#include "audio.hpp"
#include "vst3.hpp"
#include <cstdio>
#include <shellapi.h>

struct TestEffect final : Effect {
    float mul, add;
    bool active = false;
    TestEffect(float m, float a) : mul(m), add(a) {}
    void prepare(double) override {}
    void deactivate() override {}
    void show(HWND, bool) override {}
    unsigned latency() override { return 5; }
    void processing(bool on) override { active = on; }
    bool process(float *l, float *r, int n) override {
        for (int i = 0; i < n; i++) {
            l[i] = l[i] * mul + add;
            r[i] = r[i] * mul - add;
        }
        return active;
    }
};
inline void checkRack() {
    Rack rack;
    auto test = [&](float a, float b, unsigned delay) {
        float l = 1, r = 1;
        if (!rack.process(&l, &r, 1) || l != a || r != b || rack.latency() != delay)
            throw L"routing";
    };
    rack.prepare(48000);
    test(1, 1, 0);
    rack.append(std::make_shared<TestEffect>(1, 1));
    rack.append(std::make_shared<TestEffect>(2, 0));
    test(4, 0, 10);
    std::swap(rack.slots[0], rack.slots[1]);
    rack.publish();
    test(3, 1, 10);
    bool rejected = false;
    try {
        auto invalid = std::make_shared<vst::Host>();
        invalid->load(L"unsupported.file");
        rack.append(invalid);
    } catch (const wchar_t *) {
        rejected = true;
    }
    if (!rejected)
        throw L"invalid file accepted";
    test(3, 1, 10);
    rack.slots[0].bypass = true;
    rack.publish();
    test(2, 0, 5);
    rack.bypass = true;
    rack.publish();
    test(1, 1, 0);
    rack.bypass = false;
    rack.slots.clear();
    rack.publish();
    test(1, 1, 0);
    rack.stop();
    auto fifo = std::make_unique<Fifo>();
    fifo->add(.25f);
    fifo->add(.75f);
    fifo->buf[1].r = -.75f;
    float v = 1, stereo[4]{};
    renderBlock(*fifo, 1., 2, 2, false, (BYTE *)stereo, 1, v);
    if (stereo[0] != .25f || stereo[1] != .25f || stereo[2] != .75f || stereo[3] != -.75f)
        throw L"stereo";
    fifo->add(.5f);
    short pcm[2]{};
    v = .5f;
    renderBlock(*fifo, 1., 1, 2, true, (BYTE *)pcm, .5f, v);
    if (pcm[0] != 8191 || pcm[1] != 8191)
        throw L"PCM16";
    rack.prepare(48000);
    std::atomic<bool> done{}, bad{};
    std::atomic<int> blocks{};
    std::thread audio([&] {
        while (!done) {
            ++blocks;
            float l = 1, r = 1;
            if (!rack.process(&l, &r, 1) || !((l == 2 && r == 0) || (l == 1 && r == 1)))
                bad = true;
        }
        rack.finish();
    });
    while (!blocks)
        std::this_thread::yield();
    for (int i = 0; i < 10000; i++) {
        rack.append(std::make_shared<TestEffect>(1, 1));
        rack.slots.clear();
        rack.publish();
    }
    done = true;
    audio.join();
    rack.stop();
    if (bad)
        throw L"concurrent graph update";
}
inline int diagnostics(HWND owner) {
    FILE *f = nullptr;
    if (_wfopen_s(&f, L"Sing-test.txt", L"w, ccs=UTF-8"))
        return 1;
    int argc{};
    auto argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    int result = 0;
    Rack rack;
    try {
        checkRack();
        fwprintf(f, L"PASS dry, float + PCM16 stereo, order, failed add, bypass, remove, 20000 concurrent "
                    L"publications\n");
        rack.prepare(48000);
        bool editor = false;
        auto process = [&] {
            double power = 0, diff = 0;
            for (int k = 0; k < 500; ++k) {
                float l[144], r[144];
                for (int j = 0; j < 144; ++j)
                    l[j] = r[j] = .1f * sinf((k * 144 + j) * .063f);
                if (!rack.process(l, r, 144))
                    throw L"process";
                for (int j = 0; j < 144; ++j) {
                    power += l[j] * l[j] + r[j] * r[j];
                    diff += fabs(l[j] - r[j]);
                }
                if (k % 50 == 0) {
                    MSG msg;
                    while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
                        TranslateMessage(&msg);
                        DispatchMessage(&msg);
                    }
                }
            }
            fwprintf(f, L"power %.2f stereo difference %.2f delay %llu samples\n", power, diff, rack.latency());
            fflush(f);
            if (!std::isfinite(power) || power <= 0)
                throw L"invalid output";
        };
        for (int i = 2; i < argc; i++) {
            if (!wcscmp(argv[i], L"--editors")) {
                editor = true;
                continue;
            }
            auto e = std::make_shared<vst::Host>();
            fwprintf(f, L"Loading %ls\n", std::filesystem::path(argv[i]).filename().c_str());
            fflush(f);
            e->load(argv[i]);
            rack.append(e);
            if (editor)
                e->show(owner, true);
            process();
        }
        if (!rack.slots.empty()) {
            rack.bypass = true;
            rack.publish();
            process();
            rack.bypass = false;
            std::reverse(rack.slots.begin(), rack.slots.end());
            rack.publish();
            process();
            while (!rack.slots.empty()) {
                rack.slots.pop_back();
                rack.publish();
                process();
                rack.collect();
            }
        }
        fwprintf(f, L"PASS\n");
    } catch (const wchar_t *msg) {
        fwprintf(f, L"FAIL %ls\n", msg);
        result = 2;
    } catch (...) {
        fwprintf(f, L"FAIL exception\n");
        result = 3;
    }
    rack.stop();
    LocalFree(argv);
    fclose(f);
    return result;
}
