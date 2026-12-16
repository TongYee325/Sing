#pragma once
#include <pluginterfaces/vst/ivstaudioprocessor.h>
#include <pluginterfaces/vst/ivsteditcontroller.h>
#include <pluginterfaces/vst/ivsthostapplication.h>
#include <pluginterfaces/vst/ivstparameterchanges.h>
#include <pluginterfaces/vst/ivstmessage.h>
#include <pluginterfaces/vst/ivstprocesscontext.h>
#include <pluginterfaces/gui/iplugview.h>
#include <pluginterfaces/base/ibstream.h>
#include <map>
#include <filesystem>
#include <array>
#include "rack.hpp"
#include <vector>
#include <atomic>
#include <algorithm>
#include <memory>
#include <string>

namespace vst {
using namespace Steinberg;
using namespace Steinberg::Vst;
constexpr int block = maxBlock;

inline bool same(const TUID a, const TUID b) {
    return !memcmp(a, b, 16);
}
// Borrowed interfaces. The enclosing host outlives every plug-in reference.
#define BORROWED(IFace)                                                                                          \
    uint32 PLUGIN_API addRef() override {                                                                        \
        return 2;                                                                                                \
    }                                                                                                            \
    uint32 PLUGIN_API release() override {                                                                       \
        return 1;                                                                                                \
    }                                                                                                            \
    tresult PLUGIN_API queryInterface(const TUID id, void **p) override {                                        \
        *p = (same(id, FUnknown_iid) || same(id, IFace##_iid)) ? static_cast<IFace *>(this) : nullptr;           \
        return *p ? kResultOk : kNoInterface;                                                                    \
    }

struct Stream : IBStream {
    BORROWED(IBStream)
    std::vector<unsigned char> bytes;
    int64 pos = 0;
    tresult PLUGIN_API read(void *b, int32 n, int32 *count) override {
        if (n < 0)
            return kInvalidArgument;
        int32 got = (int32)std::clamp<int64>((int64)bytes.size() - pos, 0, n);
        if (got)
            memcpy(b, bytes.data() + pos, got);
        pos += got;
        if (count)
            *count = got;
        return got == n ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API write(void *b, int32 n, int32 *count) override {
        if (n < 0 || pos + n > 64000000)
            return kInvalidArgument;
        if (pos + n > (int64)bytes.size())
            bytes.resize(pos + n);
        if (n)
            memcpy(bytes.data() + pos, b, n);
        pos += n;
        if (count)
            *count = n;
        return kResultOk;
    }
    tresult PLUGIN_API seek(int64 p, int32 mode, int64 *out) override {
        auto offset = mode == kIBSeekCur ? pos : mode == kIBSeekEnd ? (int64)bytes.size() : 0;
        if (p < -offset || p > 64000000 - offset)
            return kInvalidArgument;
        pos = p + offset;
        if (out)
            *out = pos;
        return kResultOk;
    }
    tresult PLUGIN_API tell(int64 *out) override {
        *out = pos;
        return kResultOk;
    }
};

struct Point : IParamValueQueue {
    BORROWED(IParamValueQueue)
    ParamID key = 0;
    double val = 0;
    ParamID PLUGIN_API getParameterId() override { return key; }
    int32 PLUGIN_API getPointCount() override { return 1; }
    tresult PLUGIN_API getPoint(int32 i, int32 &offset, double &v) override {
        if (i)
            return kInvalidArgument;
        offset = 0;
        v = val;
        return kResultOk;
    }
    tresult PLUGIN_API addPoint(int32, double v, int32 &i) override {
        val = v;
        i = 0;
        return kResultOk;
    }
};
struct Changes : IParameterChanges {
    BORROWED(IParameterChanges)
    std::vector<Point> pts;
    int32 count = 0;
    int32 PLUGIN_API getParameterCount() override { return count; }
    IParamValueQueue *PLUGIN_API getParameterData(int32 i) override {
        return i >= 0 && i < count ? pts.data() + i : nullptr;
    }
    IParamValueQueue *PLUGIN_API addParameterData(const ParamID &key, int32 &i) override {
        for (i = 0; i < count; i++)
            if (pts[i].key == key)
                return pts.data() + i;
        if (count >= (int)pts.size())
            return nullptr;
        pts[count++].key = key;
        return pts.data() + i;
    }
};

struct Message final : IMessage, IAttributeList {
    std::atomic<uint32> refs{1};
    std::string name;
    std::map<std::string, std::vector<unsigned char>> attrs;
    uint32 PLUGIN_API addRef() override { return ++refs; }
    uint32 PLUGIN_API release() override {
        auto n = --refs;
        if (!n)
            delete this;
        return n;
    }
    tresult PLUGIN_API queryInterface(const TUID id, void **p) override {
        *p = nullptr;
        if (same(id, FUnknown_iid) || same(id, IMessage_iid))
            *p = static_cast<IMessage *>(this);
        if (same(id, IAttributeList_iid))
            *p = static_cast<IAttributeList *>(this);
        if (*p)
            addRef();
        return *p ? kResultOk : kNoInterface;
    }
    FIDString PLUGIN_API getMessageID() override { return name.c_str(); }
    void PLUGIN_API setMessageID(FIDString s) override { name = s ? s : ""; }
    IAttributeList *PLUGIN_API getAttributes() override { return this; }
    tresult PLUGIN_API setBinary(AttrID id, const void *p, uint32 n) override {
        auto &v = attrs[id];
        v.resize(n);
        if (n)
            memcpy(v.data(), p, n);
        return kResultOk;
    }
    tresult PLUGIN_API getBinary(AttrID id, const void *&p, uint32 &n) override {
        auto it = attrs.find(id);
        if (it == attrs.end())
            return kResultFalse;
        p = it->second.data();
        n = (uint32)it->second.size();
        return kResultOk;
    }
    tresult copy(AttrID id, void *ptr, uint32 size) {
        const void *p{};
        uint32 n{};
        if (getBinary(id, p, n) || n > size)
            return kResultFalse;
        if (n)
            memcpy(ptr, p, n);
        return kResultOk;
    }
    tresult PLUGIN_API setInt(AttrID id, int64 v) override { return setBinary(id, &v, 8); }
    tresult PLUGIN_API getInt(AttrID id, int64 &v) override { return copy(id, &v, 8); }
    tresult PLUGIN_API setFloat(AttrID id, double v) override { return setBinary(id, &v, 8); }
    tresult PLUGIN_API getFloat(AttrID id, double &v) override { return copy(id, &v, 8); }
    tresult PLUGIN_API setString(AttrID id, const TChar *s) override {
        return setBinary(id, s, (uint32)(wcslen((const wchar_t *)s) + 1) * 2);
    }
    tresult PLUGIN_API getString(AttrID id, TChar *s, uint32 n) override { return copy(id, s, n); }
};

namespace fs = std::filesystem;
inline fs::path binaryPath(fs::path p) {
    p = fs::absolute(p);
    if (_wcsicmp(p.extension().c_str(), L".vst3"))
        throw L"请选择 .vst3 文件。";
    if (fs::is_directory(p))
        p = p / L"Contents" / L"x86_64-win" / p.filename();
    return p;
}
// Each module is initialized once even if several slots use the same effect.
struct Module {
    HMODULE dll{};
    IPluginFactory *factory{};
    bool ready = false;
    ~Module() {
        if (factory)
            factory->release();
        if (dll) {
            auto exitDll = (bool (*)())GetProcAddress(dll, "ExitDll");
            if (ready && exitDll)
                exitDll();
            FreeLibrary(dll);
        }
    }
    static std::shared_ptr<Module> acquire(const fs::path &path) {
        static std::map<fs::path, std::weak_ptr<Module>> cache;
        auto key = fs::canonical(path);
        auto &entry = cache[key];
        if (auto existing = entry.lock())
            return existing;
        auto m = std::make_shared<Module>();
        m->dll = LoadLibraryExW(key.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if (!m->dll)
            throw L"加载失败，请检查插件是否为 Windows 64 位 VST3。";
        auto init = (bool (*)())GetProcAddress(m->dll, "InitDll");
        auto get = (IPluginFactory * (*)()) GetProcAddress(m->dll, "GetPluginFactory");
        m->ready = !init || init();
        if (!m->ready || !get || !(m->factory = get()))
            throw L"插件初始化失败。";
        entry = m;
        return m;
    }
};
struct Host final : Effect, IHostApplication, IComponentHandler, IPlugFrame {
    uint32 PLUGIN_API addRef() override { return 2; }
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API queryInterface(const TUID id, void **p) override {
        *p = nullptr;
        if (same(id, FUnknown_iid) || same(id, IHostApplication_iid))
            *p = static_cast<IHostApplication *>(this);
        if (same(id, IComponentHandler_iid))
            *p = static_cast<IComponentHandler *>(this);
        if (same(id, IPlugFrame_iid))
            *p = static_cast<IPlugFrame *>(this);
        return *p ? kResultOk : kNoInterface;
    }
    tresult PLUGIN_API getName(String128 s) override {
        memcpy(s, L"Sing", 10);
        return kResultOk;
    }
    tresult PLUGIN_API createInstance(TUID, TUID id, void **p) override {
        auto obj = new Message;
        auto result = obj->queryInterface(id, p);
        obj->release();
        return result;
    }
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    struct Param {
        ParamID key;
        std::atomic<double> next{-1.};
    };
    std::unique_ptr<Param[]> params;
    int total = 0;
    tresult PLUGIN_API performEdit(ParamID id, double value) override {
        for (int i = 0; i < total; i++)
            if (params[i].key == id) {
                params[i].next.store(value);
                return kResultOk;
            }
        return kResultFalse;
    }
    tresult PLUGIN_API restartComponent(int32 f) override {
        // UI polls latency. Bus and component reloads require removing the effect.
        return (f & ~kLatencyChanged) ? kResultFalse : kResultOk;
    }
    HWND panel = nullptr;
    tresult PLUGIN_API resizeView(IPlugView *v, ViewRect *r) override {
        if (!panel || !r || !v)
            return kResultFalse;
        RECT rect{0, 0, r->getWidth(), r->getHeight()};
        AdjustWindowRect(&rect, (DWORD)GetWindowLongPtrW(panel, GWL_STYLE), FALSE);
        SetWindowPos(panel, nullptr, 0, 0, rect.right - rect.left, rect.bottom - rect.top,
                     SWP_NOZORDER | SWP_NOMOVE | SWP_NOACTIVATE);
        return v->onSize(r);
    }
    std::shared_ptr<Module> module;
    IComponent *comp{};
    IAudioProcessor *dsp{};
    IEditController *edit{};
    Steinberg::Vst::IConnectionPoint *a{}, *b{};
    IPlugView *view{};
    bool combined = false, initialized = false, editorInit = false, active = false, attached = false;
    int channels = 0;
    Changes changes;
    float left[block]{}, right[block]{}, spare[block]{};
    ProcessContext context{};
    static void check(bool ok, const wchar_t *msg) {
        if (!ok)
            throw msg;
    }
    // Optional user settings live beside the executable, outside the repository.
    // Read only explicitly named normalized parameters. Never load plug-ins from config.
    void applyLocalDefaults() {
        wchar_t exe[32768]{};
        if (!GetModuleFileNameW(nullptr, exe, _countof(exe)))
            return;
        auto file = fs::path(exe).parent_path() / L"Sing.local.ini";
        wchar_t keys[4096]{};
        auto size = GetPrivateProfileSectionW(name.c_str(), keys, _countof(keys), file.c_str());
        if (!size || size >= _countof(keys) - 2)
            return;
        for (auto line = keys; *line; line += wcslen(line) + 1) {
            auto split = wcschr(line, L'=');
            if (!split)
                continue;
            std::wstring key(line, split);
            wchar_t *end = nullptr;
            double v = wcstod(split + 1, &end);
            if (end == split + 1 || *end || !(v >= 0 && v <= 1))
                continue;
            for (int i = 0; i < edit->getParameterCount(); i++) {
                ParameterInfo pi{};
                if (edit->getParameterInfo(i, pi) || pi.flags & ParameterInfo::kIsReadOnly)
                    continue;
                pi.title[127] = 0;
                if (key == (const wchar_t *)pi.title) {
                    // The controller can decline UI updates even when the processor
                    // accepts edits. Deliver both parts of the VST3 parameter change.
                    edit->setParamNormalized(pi.id, v);
                    performEdit(pi.id, v);
                    break;
                }
            }
        }
    }
    void load(const fs::path &path) {
        name = path.stem().wstring();
        module = Module::acquire(binaryPath(path));
        auto factory = module->factory;
        for (int i = 0; i < factory->countClasses(); i++) {
            PClassInfo info{};
            if (!factory->getClassInfo(i, &info) && strcmp(info.category, kVstAudioEffectClass) == 0) {
                factory->createInstance(info.cid, IComponent_iid, (void **)&comp);
                if (comp)
                    break;
            }
        }
        auto host = static_cast<IHostApplication *>(this);
        check(comp && !comp->initialize(host), L"插件未能启动，请检查授权。");
        initialized = true;
        comp->queryInterface(IAudioProcessor_iid, (void **)&dsp);
        check(dsp && !dsp->canProcessSampleSize(kSample32), L"插件不支持浮点处理。");
        comp->queryInterface(IEditController_iid, (void **)&edit);
        combined = edit != nullptr;
        TUID cid{};
        if (!combined && !comp->getControllerClassId(cid)) {
            factory->createInstance(cid, IEditController_iid, (void **)&edit);
            check(edit && !edit->initialize(host), L"插件控制器不可用。");
            editorInit = true;
            comp->queryInterface(IConnectionPoint_iid, (void **)&a);
            edit->queryInterface(IConnectionPoint_iid, (void **)&b);
            if (a && b) {
                a->connect(b);
                b->connect(a);
            }
        }
        if (edit) {
            edit->setComponentHandler(this);
            if (!combined) {
                Stream state;
                if (!comp->getState(&state)) {
                    state.pos = 0;
                    edit->setComponentState(&state);
                }
            }
            const int count = edit->getParameterCount();
            check(count >= 0 && count < 65536, L"插件参数数量异常。");
            params = std::make_unique<Param[]>(count);
            changes.pts.resize(count);
            for (int i = 0; i < count; i++) {
                ParameterInfo pi{};
                if (!edit->getParameterInfo(i, pi))
                    params[total++].key = pi.id;
            }
            applyLocalDefaults();
        }
        int ni = comp->getBusCount(kAudio, kInput), no = comp->getBusCount(kAudio, kOutput);
        check(ni >= 1 && ni <= 16 && no >= 1 && no <= 16, L"需要带音频输入和输出的效果器。");
        busesIn.resize(ni);
        busesOut.resize(no);
        std::vector<SpeakerArrangement> il(ni), ol(no);
        for (int i = 0; i < ni; i++)
            dsp->getBusArrangement(kInput, i, il[i]);
        for (int i = 0; i < no; i++)
            dsp->getBusArrangement(kOutput, i, ol[i]);
        for (auto layout : {SpeakerArr::kStereo, SpeakerArr::kMono}) {
            il[0] = ol[0] = layout;
            if (!dsp->setBusArrangements(il.data(), ni, ol.data(), no))
                break;
        }
        for (auto dir : {kInput, kOutput}) {
            auto &buses = dir == kInput ? busesIn : busesOut;
            for (int i = 0; i < (int)buses.size(); ++i) {
                BusInfo info{};
                check(!comp->getBusInfo(kAudio, dir, i, info) && info.channelCount > 0 && info.channelCount <= 64,
                      L"不支持此插件总线。");
                buses[i].numChannels = info.channelCount;
                buses[i].channelBuffers32 = unused;
                comp->activateBus(kAudio, dir, i, i == 0);
            }
        }
        channels = busesIn.front().numChannels;
        check((channels == 1 || channels == 2) && busesOut.front().numChannels == channels,
              L"仅支持单声道或立体声效果器。");
    }
    std::vector<AudioBusBuffers> busesIn, busesOut;
    float *unused[64]{};
    unsigned latency() override { return dsp->getLatencySamples(); }
    void processing(bool run) override { dsp->setProcessing(run); }
    void prepare(double rate) override {
        deactivate();
        ProcessSetup setup{kRealtime, kSample32, block, rate};
        check(!dsp->setupProcessing(setup) && !comp->setActive(true), L"插件不支持当前采样率。");
        active = true;
        context = {};
        context.sampleRate = rate;
        context.state = ProcessContext::kPlaying;
    }
    void deactivate() override {
        if (active) {
            comp->setActive(false);
            active = false;
        }
    }
    void show(HWND parent, bool hidden = false) override {
        check(edit, L"此插件没有控制面板。");
        if (!panel)
            panel = CreateWindow(L"SingEditor", name.c_str(), WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                                 CW_USEDEFAULT, CW_USEDEFAULT, 780, 560, parent, nullptr,
                                 GetModuleHandle(nullptr), nullptr);
        check(panel, L"无法创建插件窗口。");
        if (!view)
            view = edit->createView(ViewType::kEditor);
        check(view, L"插件界面不可用。");
        if (!attached) {
            view->setFrame(this);
            ViewRect r{};
            check(!view->getSize(&r), L"插件界面尺寸读取失败。");
            check(!view->attached(panel, kPlatformTypeHWND), L"无法打开插件界面。");
            attached = true;
            if (!view->getSize(&r))
                resizeView(view, &r);
        }
        if (!hidden) {
            ShowWindow(panel, SW_SHOWNORMAL);
            SetForegroundWindow(panel);
        }
    }
    bool process(float *l, float *r, int n) override {
        if (channels == 1)
            for (int i = 0; i < n; ++i)
                spare[i] = .5f * (l[i] + r[i]);
        float *ins[]{channels == 1 ? spare : l, r}, *outs[]{left, right};
        busesIn[0].channelBuffers32 = ins;
        busesOut[0].channelBuffers32 = outs;
        busesIn[0].silenceFlags = busesOut[0].silenceFlags = 0;
        changes.count = 0;
        for (int i = 0; i < total; i++) {
            if (params[i].next.load(std::memory_order_relaxed) < 0)
                continue;
            Point &p = changes.pts[changes.count++];
            p.key = params[i].key;
            p.val = params[i].next.exchange(-1.);
        }
        ProcessData data;
        data.numInputs = (int)busesIn.size();
        data.numOutputs = (int)busesOut.size();
        data.inputs = busesIn.data();
        data.outputs = busesOut.data();
        data.numSamples = n;
        data.inputParameterChanges = &changes;
        data.processContext = &context;
        if (dsp->process(data) != kResultOk)
            return false;
        context.projectTimeSamples += n;
        for (int j = 0; j < 2; j++) {
            int index = channels == 1 ? 0 : j;
            auto dest = j ? r : l;
            if (busesOut[0].silenceFlags & (1ull << index))
                std::fill_n(dest, n, 0.f);
            else
                std::copy_n(outs[index], n, dest);
        }
        return true;
    }
    ~Host() {
        if (view) {
            if (attached)
                view->removed();
            view->setFrame(nullptr);
            view->release();
        }
        if (panel)
            DestroyWindow(panel);
        deactivate();
        if (a && b) {
            a->disconnect(b);
            b->disconnect(a);
        }
        if (a)
            a->release();
        if (b)
            b->release();
        if (edit) {
            if (combined || editorInit)
                edit->setComponentHandler(nullptr);
            if (editorInit)
                edit->terminate();
            edit->release();
        }
        if (dsp)
            dsp->release();
        if (comp) {
            if (initialized)
                comp->terminate();
            comp->release();
        }
    }
};
#undef BORROWED
} // namespace vst
