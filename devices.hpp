#pragma once
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <avrt.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <thread>
#include <string>
#include <vector>
using Microsoft::WRL::ComPtr;
using std::wstring;
inline void hr(HRESULT h) {
    if (FAILED(h))
        throw h;
}
struct Device {
    wstring id, name;
    unsigned rate = 0, channels = 0, minPeriod = 0, normal = 0;
    bool preferred = false;
};
inline ComPtr<IMMDeviceEnumerator> enumerator() {
    ComPtr<IMMDeviceEnumerator> e;
    hr(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&e)));
    return e;
}
inline wstring deviceId(IMMDevice *d) {
    LPWSTR id{};
    hr(d->GetId(&id));
    wstring s = id;
    CoTaskMemFree(id);
    return s;
}
inline ComPtr<IAudioClient3> client(IMMDevice *device, bool input) {
    ComPtr<IAudioClient3> c;
    hr(device->Activate(__uuidof(IAudioClient3), CLSCTX_ALL, nullptr, (void **)c.GetAddressOf()));
    AudioClientProperties prop{sizeof(prop), FALSE, input ? AudioCategory_Other : AudioCategory_Media,
                               AUDCLNT_STREAMOPTIONS_NONE};
    c->SetClientProperties(&prop);
    return c;
}
struct Mix {
    WAVEFORMATEX *f{};
    explicit Mix(IAudioClient3 *c) { hr(c->GetMixFormat(&f)); }
    ~Mix() { CoTaskMemFree(f); }
    bool floating() const {
        return f->wBitsPerSample == 32 &&
               (f->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                (f->wFormatTag == WAVE_FORMAT_EXTENSIBLE &&
                 ((WAVEFORMATEXTENSIBLE *)f)->SubFormat == KSDATAFORMAT_SUBTYPE_IEEE_FLOAT));
    }
};
inline std::vector<Device> devices(EDataFlow flow) {
    auto e = enumerator();
    ComPtr<IMMDevice> def;
    wstring preferred;
    if (SUCCEEDED(e->GetDefaultAudioEndpoint(flow, eConsole, &def)))
        preferred = deviceId(def.Get());
    ComPtr<IMMDeviceCollection> col;
    hr(e->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &col));
    UINT n = 0;
    hr(col->GetCount(&n));
    std::vector<Device> list;
    for (UINT i = 0; i < n; i++)
        try {
            ComPtr<IMMDevice> d;
            hr(col->Item(i, &d));
            Device info;
            info.id = deviceId(d.Get());
            info.preferred = info.id == preferred;
            ComPtr<IPropertyStore> prop;
            hr(d->OpenPropertyStore(STGM_READ, &prop));
            PROPVARIANT v{};
            hr(prop->GetValue(PKEY_Device_FriendlyName, &v));
            if (v.vt == VT_LPWSTR)
                info.name = v.pwszVal;
            PropVariantClear(&v);
            auto c = client(d.Get(), flow == eCapture);
            Mix mix(c.Get());
            info.rate = mix.f->nSamplesPerSec;
            info.channels = mix.f->nChannels;
            UINT32 step{}, maxp{};
            c->GetSharedModeEnginePeriod(mix.f, &info.normal, &step, &info.minPeriod, &maxp);
            list.push_back(info);
        } catch (HRESULT) {
        }
    return list;
}
struct Event {
    HANDLE h = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    ~Event() {
        if (h)
            CloseHandle(h);
    }
};
struct Endpoint {
    Event ev;
    ComPtr<IAudioClient3> c;
    UINT32 rate{}, ch{}, frames{}, period{};
    bool fallback = false;
    void open(const Device &info, bool input, bool stable) {
        ComPtr<IMMDevice> d;
        hr(enumerator()->GetDevice(info.id.c_str(), &d));
        c = client(d.Get(), input);
        Mix mix(c.Get());
        if (!mix.floating())
            throw L"设备不支持浮点混音，请更换设备。";
        rate = mix.f->nSamplesPerSec;
        ch = mix.f->nChannels;
        UINT32 def{}, step{}, minp{}, maxp{};
        constexpr DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
        if (FAILED(c->GetSharedModeEnginePeriod(mix.f, &def, &step, &minp, &maxp)) ||
            FAILED(c->InitializeSharedAudioStream(flags, stable ? def : minp, mix.f, nullptr))) {
            fallback = true;
            c.Reset();
            c = client(d.Get(), input);
            hr(c->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, 0, 0, mix.f, nullptr));
        }
        hr(c->SetEventHandle(ev.h));
        hr(c->GetBufferSize(&frames));
        WAVEFORMATEX *fmt = nullptr;
        if (FAILED(c->GetCurrentSharedModeEnginePeriod(&fmt, &period)) || !period)
            period = fallback || stable ? def : minp;
        CoTaskMemFree(fmt);
        if (!period)
            period = rate / 100;
        if (ch == 0 || !rate || !frames)
            throw E_FAIL;
    }
    bool pcm = false;
    void exclusive(const Device &info, bool input, unsigned ms) {
        ComPtr<IMMDevice> d;
        hr(enumerator()->GetDevice(info.id.c_str(), &d));
        c = client(d.Get(), input);
        REFERENCE_TIME normal{}, minimum{};
        hr(c->GetDevicePeriod(&normal, &minimum));
        REFERENCE_TIME t = std::max<REFERENCE_TIME>(minimum, ms * 10000);
        rate = info.rate;
        ch = std::min(info.channels, 2u);
        pcm = true;
        WAVEFORMATEX fmt{WAVE_FORMAT_PCM, (WORD)ch, rate, rate * ch * 2, (WORD)(ch * 2), 16, 0};
        hr(c->IsFormatSupported(AUDCLNT_SHAREMODE_EXCLUSIVE, &fmt, nullptr));
        auto init = [&] {
            return c->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, AUDCLNT_STREAMFLAGS_EVENTCALLBACK, t, t, &fmt,
                                 nullptr);
        };
        auto res = init();
        if (res == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
            hr(c->GetBufferSize(&frames));
            t = (10000000LL * frames + rate / 2) / rate;
            c.Reset();
            c = client(d.Get(), input);
            res = init();
        }
        hr(res);
        hr(c->SetEventHandle(ev.h));
        hr(c->GetBufferSize(&frames));
        period = frames;
    }
    ~Endpoint() {
        if (c)
            c->Stop();
    }
};
