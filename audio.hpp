#pragma once
#include "devices.hpp"
#include "rack.hpp"
#include <cmath>
#include <array>
#include <algorithm>

enum class Mode {
    shared,
    fast,
    relaxed,
    stable
};

// Single audio thread owns both endpoints. Keep just enough captured samples
// for the next render event, correcting independent device clocks gradually.
struct Stereo {
    float l = 0, r = 0;
};
struct Fifo {
    static constexpr unsigned size = 65536, mask = size - 1;
    std::array<Stereo, size> buf{};
    unsigned head = 0, tail = 0;
    double phase = 0;
    unsigned count() const { return head - tail; }
    void add(float sample) { buf[head++ & mask] = {sample, sample}; }
    Stereo pop(double step) {
        Stereo f = buf[tail & mask];
        if (phase > 0 && count() > 1) {
            auto b = buf[(tail + 1) & mask];
            f.l += float(phase) * (b.l - f.l);
            f.r += float(phase) * (b.r - f.r);
        }
        phase += step;
        unsigned consume = std::min(count(), (unsigned)phase);
        tail += consume;
        phase -= consume;
        if (tail == head)
            phase = 0;
        return f;
    }
};
inline void renderBlock(Fifo &fifo, double step, unsigned chunk, unsigned channels, bool pcm, BYTE *ptr,
                        float target, float &volume) {
    for (unsigned i = 0; i < chunk; i++) {
        volume += std::clamp(target - volume, -0.003f, 0.003f);
        auto frame = fifo.pop(step);
        for (unsigned j = 0; j < channels; j++) {
            float v = (channels == 1 ? .5f * (frame.l + frame.r)
                       : j == 0      ? frame.l
                       : j == 1      ? frame.r
                                     : 0.f) *
                      volume;
            auto value = std::isfinite(v) ? std::clamp(v, -.9f, .9f) : 0.f;
            if (pcm)
                ((short *)ptr)[i * channels + j] = (short)(value * 32767.f);
            else
                ((float *)ptr)[i * channels + j] = value;
        }
    }
}
struct Engine {
    Event shutdown;
    std::thread worker;
    std::atomic<float> gain{0.25f}, peak{0};
    std::atomic<unsigned> inPeriod{}, outPeriod{}, xruns{}, rendered{}, captured{};
    std::atomic<bool> running{}, done{}, fallback{};
    wstring error;
    ~Engine() { stop(); }
    void stop() {
        if (worker.joinable()) {
            SetEvent(shutdown.h);
            worker.join();
        }
        running = false;
        peak = 0;
    }
    void start(Device input, Device output, Mode mode, Rack *fx, bool silentTest = false) {
        stop();
        ResetEvent(shutdown.h);
        error.clear();
        done = false;
        xruns = rendered = captured = 0;
        inPeriod = outPeriod = 0;
        fallback = false;
        worker = std::thread([=, this] {
            auto init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            try {
                hr(init);
                run(input, output, mode, fx, silentTest);
            } catch (HRESULT code) {
                wchar_t s[64];
                swprintf_s(s, L" (0x%08lX)", (DWORD)code);
                if (code == AUDCLNT_E_DEVICE_IN_USE || code == AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED)
                    error = L"设备被占用或禁止独占，请切换到共享模式。";
                else if (code == E_ACCESSDENIED)
                    error = L"请在 Windows 隐私设置中允许桌面应用使用麦克风。";
                else if (code == AUDCLNT_E_DEVICE_INVALIDATED)
                    error = L"设备已断开，请刷新列表。";
                else
                    error = L"设备无法使用，请刷新或切换共享模式。";
                error += s;
            } catch (const wchar_t *s) {
                error = s;
            } catch (...) {
                error = L"音频处理异常，请旁通插件后重试。";
            }
            if (SUCCEEDED(init))
                CoUninitialize();
            running = false;
            done = true;
        });
    }
    struct Priority {
        DWORD index = 0;
        HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &index);
        Priority() {
            if (task)
                AvSetMmThreadPriority(task, AVRT_PRIORITY_CRITICAL);
        }
        ~Priority() {
            if (task)
                AvRevertMmThreadCharacteristics(task);
        }
    };
    struct Processing {
        Rack *fx;
        explicit Processing(Rack *p) : fx(p) {}
        ~Processing() {
            if (fx)
                fx->finish();
        }
    };
    void run(const Device &input, const Device &output, Mode mode, Rack *fx, bool silentTest) {
        Endpoint in, out;
        bool exclusive = mode == Mode::fast || mode == Mode::relaxed;
        bool stable = mode == Mode::stable;
        if (exclusive) {
            auto ms = mode == Mode::fast ? 3u : 6u;
            in.exclusive(input, true, ms);
            out.exclusive(output, false, ms);
        } else {
            in.open(input, true, stable);
            out.open(output, false, stable);
        }
        if (in.rate != input.rate || out.rate != output.rate)
            throw L"设备格式已变化，请刷新。";
        inPeriod = in.period;
        outPeriod = out.period;
        fallback = in.fallback || out.fallback;
        ComPtr<IAudioCaptureClient> capture;
        ComPtr<IAudioRenderClient> render;
        hr(in.c->GetService(IID_PPV_ARGS(&capture)));
        hr(out.c->GetService(IID_PPV_ARGS(&render)));
        auto fifo = std::make_unique<Fifo>();
        float left[maxBlock]{}, right[maxBlock]{};
        const double ratio = double(in.rate) / out.rate;
        const unsigned chunk = std::min(out.period, out.frames);
        const unsigned need = (unsigned)ceil(chunk * ratio);
        const unsigned reserve = stable ? std::max(need, in.period) : 0;
        const unsigned bound = std::max(need, in.period);
        if (bound > Fifo::size / 8)
            throw L"缓冲过大，请更换设备。";
        Processing processing(fx);
        Priority priority;
        BYTE *ptr = nullptr;
        hr(render->GetBuffer(chunk, &ptr));
        hr(render->ReleaseBuffer(chunk, AUDCLNT_BUFFERFLAGS_SILENT));
        hr(in.c->Start());
        hr(out.c->Start());
        running = true;
        HANDLE events[]{shutdown.h, in.ev.h, out.ev.h};
        bool pending = false, started = false;
        float volume = 0;
        double drift = 0;
        auto lastCapture = GetTickCount64(), lastRender = lastCapture;
        while (true) {
            auto ev = WaitForMultipleObjects(3, events, FALSE, 1000);
            if (ev == WAIT_OBJECT_0)
                break;
            auto now = GetTickCount64();
            if (ev > 2 || now - lastCapture > 1500 || now - lastRender > 1500)
                throw L"设备长时间无响应，请重新连接。";
            // Exclusive capture consumes exactly its own notification. Shared
            // streams can drain queued packets on either event. Never hold an
            // endpoint buffer while running the plug-in.
            while (!exclusive || ev == 1) {
                UINT32 n{};
                DWORD flags{};
                auto res = capture->GetBuffer(&ptr, &n, &flags, nullptr, nullptr);
                if (res == AUDCLNT_S_BUFFER_EMPTY)
                    break;
                hr(res);
                if (!n) {
                    capture->ReleaseBuffer(0);
                    break;
                }
                lastCapture = now;
                if (started && (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY))
                    ++xruns;
                if (n > in.frames || n >= Fifo::size / 2)
                    throw E_FAIL;
                float level = 0;
                if (fifo->count() + n >= Fifo::size) {
                    fifo->tail = fifo->head;
                    fifo->phase = 0;
                    ++xruns;
                }
                for (unsigned i = 0; i < n; i++) {
                    float x = 0;
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT)) {
                        auto k = i * in.ch;
                        x = in.pcm ? ((short *)ptr)[k] / 32768.f : ((float *)ptr)[k];
                    }
                    if (!std::isfinite(x))
                        x = 0;
                    level = std::max(level, fabsf(x));
                    fifo->add(x);
                }
                hr(capture->ReleaseBuffer(n));
                captured += n;
                if (level > peak.load())
                    peak.store(level);
                if (fx) {
                    unsigned begin = fifo->head - n;
                    for (unsigned i = 0; i < n;) {
                        int len = (int)std::min(n - i, (unsigned)maxBlock);
                        for (int j = 0; j < len; j++) {
                            auto v = fifo->buf[(begin + i + j) & Fifo::mask];
                            left[j] = v.l;
                            right[j] = v.r;
                        }
                        if (!fx->process(left, right, len))
                            throw L"插件处理失败，请旁通或移除后重试。";
                        for (int j = 0; j < len; j++)
                            fifo->buf[(begin + i + j) & Fifo::mask] = {left[j], right[j]};
                        i += len;
                    }
                }
                if (exclusive)
                    break;
            }
            if (ev == 2) {
                lastRender = now;
                if (pending && started)
                    ++xruns;
                pending = true;
            }
            if (!pending)
                continue;
            if (!exclusive) {
                UINT32 padding = 0;
                hr(out.c->GetCurrentPadding(&padding));
                if (padding + chunk > out.frames) {
                    pending = false;
                    continue;
                }
            }
            // An output notification can precede the corresponding input.
            // Shared mode can wait for input. Exclusive mode must submit
            // a full buffer for every notification, even during startup.
            if (fifo->count() < need + (started ? 0 : reserve)) {
                if (exclusive) {
                    if (started)
                        ++xruns;
                    hr(render->GetBuffer(chunk, &ptr));
                    memset(ptr, 0, chunk * out.ch * 2);
                    hr(render->ReleaseBuffer(chunk, 0));
                    pending = false;
                }
                continue;
            }
            pending = false;
            started = true;
            if (fifo->count() > need + reserve + bound * 2) {
                fifo->tail = fifo->head - need - reserve;
                fifo->phase = 0;
                ++xruns;
            }
            double excess = double(fifo->count()) - need - reserve;
            double correction = std::clamp((excess - bound * 0.7) / bound, 0., 1.) * 0.002;
            if (excess < bound * 0.2 && ratio != 1.)
                correction = -0.0005;
            drift = 0.98 * drift + 0.02 * correction;
            double step = std::min(ratio * (1. + drift), (fifo->count() - fifo->phase) / chunk);
            hr(render->GetBuffer(chunk, &ptr));
            float target = silentTest ? 0.f : gain.load();
            renderBlock(*fifo, step, chunk, out.ch, out.pcm, ptr, target, volume);
            hr(render->ReleaseBuffer(chunk, silentTest && !exclusive ? AUDCLNT_BUFFERFLAGS_SILENT : 0));
            rendered += chunk;
        }
    }
};
