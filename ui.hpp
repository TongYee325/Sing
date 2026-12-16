#pragma once
#include <gdiplus.h>
#include <commctrl.h>
#include <windowsx.h>
#include "diagnostics.hpp"
#include <commdlg.h>
#include <shlobj.h>
#include <dwmapi.h>
#pragma comment(                                                                                                 \
    linker,                                                                                                      \
    "/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
using namespace Gdiplus;

namespace ui {
constexpr int width = 880, height = 650, capacity = 6;
constexpr DWORD ink = 0xF3F6FC, muted = 0xA6B3C7, teal = 0x64E5C2, white = 0x172132, light = 0x263349,
                accent = 0x9BA9FF, bg = 0x0D1421, red = 0xFF9293, field = 0x222F44;
constexpr int startId = 11, volId = 16, addId = 17, allId = 18, refreshId = 19;
inline Color col(DWORD rgb) {
    return Color(0xff000000 | rgb);
}
struct Canvas {
    Graphics g;
    explicit Canvas(HDC dc, float scale) : g(dc) {
        g.ScaleTransform(scale, scale);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    }
    void text(const wstring &s, int x, int y, int w, int h, int size, DWORD color = ink, bool bold = false,
              StringAlignment align = StringAlignmentNear) {
        Font font(L"Microsoft YaHei UI", (REAL)size, bold ? FontStyleBold : FontStyleRegular, UnitPixel);
        SolidBrush brush(col(color));
        StringFormat fmt;
        fmt.SetLineAlignment(StringAlignmentCenter);
        fmt.SetAlignment(align);
        fmt.SetFormatFlags(StringFormatFlagsNoWrap);
        fmt.SetTrimming(StringTrimmingEllipsisCharacter);
        g.DrawString(s.c_str(), -1, &font, RectF((REAL)x, (REAL)y, (REAL)w, (REAL)h), &fmt, &brush);
    }
    void box(int x, int y, int w, int h, int r, DWORD color) {
        if (w <= 0 || h <= 0)
            return;
        SolidBrush b(col(color));
        int d = std::min({2 * r, h, w});
        if (!d) {
            g.FillRectangle(&b, x, y, w, h);
            return;
        }
        GraphicsPath path;
        path.AddArc(x, y, d, d, 180, 90);
        path.AddArc(x + w - d, y, d, d, 270, 90);
        path.AddArc(x + w - d, y + h - d, d, d, 0, 90);
        path.AddArc(x, y + h - d, d, d, 90, 90);
        path.CloseFigure();
        g.FillPath(&b, &path);
    }
};
inline LRESULT CALLBACK volumeProc(HWND w, UINT msg, WPARAM a, LPARAM b, UINT_PTR, DWORD_PTR) {
    if (msg == WM_PAINT || msg == WM_PRINTCLIENT) {
        PAINTSTRUCT paint{};
        auto dc = msg == WM_PAINT ? BeginPaint(w, &paint) : (HDC)a;
        RECT r{};
        GetClientRect(w, &r);
        auto pos = (int)SendMessage(w, TBM_GETPOS, 0, 0);
        int radius = r.bottom / 4, cy = r.bottom / 2;
        RECT track{};
        SendMessage(w, TBM_GETCHANNELRECT, 0, (LPARAM)&track);
        int x = track.left + (track.right - track.left) * pos / 100;
        Canvas c(dc, 1.f);
        c.g.Clear(col(white));
        int thick = std::max(4, cy / 4);
        c.box(track.left, cy - thick / 2, track.right - track.left, thick, thick / 2, 0x344359);
        c.box(track.left, cy - thick / 2, x - track.left, thick, thick / 2, teal);
        if (GetFocus() == w)
            c.box(x - radius - 3, cy - radius - 3, 2 * radius + 6, 2 * radius + 6, radius + 3, 0x338576);
        c.box(x - radius, cy - radius, 2 * radius, 2 * radius, radius, teal);
        if (msg == WM_PAINT)
            EndPaint(w, &paint);
        return 0;
    }
    if (msg == WM_ERASEBKGND)
        return 1;
    auto result = DefSubclassProc(w, msg, a, b);
    if (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_MOUSEMOVE || msg == WM_KEYDOWN ||
        msg == WM_SETFOCUS || msg == WM_KILLFOCUS)
        InvalidateRect(w, nullptr, FALSE);
    return result;
}
inline wstring number(double v) {
    wchar_t buf[32];
    swprintf_s(buf, L"%.1f", v);
    return buf;
}

namespace fs = std::filesystem;
inline int popup(HWND w, HWND anchor, HMENU menu) {
    RECT r{};
    GetWindowRect(anchor, &r);
    auto choice =
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN, r.left, r.bottom, 0, w, nullptr);
    DestroyMenu(menu);
    return choice;
}
inline void scan(std::map<wstring, std::vector<fs::path>> &groups, const fs::path &root, int depth = 0) {
    if (depth > 8)
        return;
    std::error_code ec;
    for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         it != end && !ec; it.increment(ec)) {
        auto p = it->path();
        if (!_wcsicmp(p.extension().c_str(), L".vst3")) {
            groups[p.parent_path().filename().wstring()].push_back(p);
        } else if (it->is_directory(ec) && !(GetFileAttributes(p.c_str()) & FILE_ATTRIBUTE_REPARSE_POINT))
            scan(groups, p, depth + 1);
    }
}
inline fs::path choosePlugin(HWND window, HWND anchor, bool browse) {
    if (!browse) {
        std::map<wstring, std::vector<fs::path>> groups;
        for (auto key : {&FOLDERID_ProgramFilesCommon, &FOLDERID_LocalAppData}) {
            PWSTR p{};
            if (SUCCEEDED(SHGetKnownFolderPath(*key, 0, nullptr, &p))) {
                auto root = fs::path(p);
                CoTaskMemFree(p);
                if (key == &FOLDERID_LocalAppData)
                    root /= L"Programs\\Common";
                scan(groups, root / L"VST3");
            }
        }
        std::vector<fs::path> paths;
        auto menu = CreatePopupMenu();
        AppendMenu(menu, MF_STRING, 1, L"从文件添加…\tCtrl+O");
        if (!groups.empty())
            AppendMenu(menu, MF_SEPARATOR, 0, nullptr);
        for (auto &[group, items] : groups) {
            auto sub = CreatePopupMenu();
            std::sort(items.begin(), items.end());
            for (auto &path : items) {
                paths.push_back(path);
                AppendMenu(sub, MF_STRING, paths.size() + 1, path.stem().c_str());
            }
            AppendMenu(menu, MF_POPUP, (UINT_PTR)sub, group.c_str());
        }
        auto id = popup(window, anchor, menu);
        if (!id)
            return {};
        if (id >= 2)
            return paths.at(id - 2);
    }
    wchar_t file[32768]{};
    OPENFILENAME ofn{sizeof(ofn)};
    ofn.hwndOwner = window;
    ofn.lpstrFilter = L"Windows x64 VST3\0*.vst3\0\0";
    ofn.lpstrTitle = L"选择受信任的 VST3 效果器";
    ofn.lpstrFile = file;
    ofn.nMaxFile = _countof(file);
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileName(&ofn) ? fs::path(file) : fs::path();
}
struct App {
    HWND window{}, volume{}, start{}, refresh{}, add{}, all{}, choice[3]{}, row[capacity][5]{};
    HICON logo{};
    float scale = 1;
    std::vector<Device> io[2];
    int sel[3]{};
    const wchar_t *modes[4]{L"共享   ·   可播放伴奏", L"独占   ·   极速  3 ms", L"独占   ·   均衡  6 ms",
                            L"共享   ·   稳定优先"};
    Rack rack;
    Engine audio;
    bool live = false, busy = false;
    float peak = 0;
    int percent = 25;
    wstring error;
    int px(int n) const { return (int)lroundf(n * scale); }
    int count() const { return (int)rack.slots.size(); }
    HWND button(int id, const wchar_t *label, int x, int y, int w, int h) {
        return CreateWindow(L"BUTTON", label, WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, px(x), px(y),
                            px(w), px(h), window, (HMENU)(INT_PTR)id, GetModuleHandle(nullptr), nullptr);
    }
    void init(HWND w) {
        window = w;
        logo = (HICON)LoadImage(GetModuleHandle(nullptr), MAKEINTRESOURCE(101), IMAGE_ICON, px(58), px(58), 0);
        BOOL dark = TRUE;
        DwmSetWindowAttribute(w, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        refresh = button(refreshId, L"刷新", 249, 103, 65, 28);
        for (int i = 0; i < 3; i++)
            choice[i] = button(1 + i, L"", 44, 163 + 71 * i, 268, 39);
        volume =
            CreateWindow(TRACKBAR_CLASS, L"耳返音量", WS_VISIBLE | WS_CHILD | WS_TABSTOP | TBS_NOTICKS, px(37),
                         px(432), px(282), px(33), w, (HMENU)(INT_PTR)volId, GetModuleHandle(nullptr), nullptr);
        SetWindowSubclass(volume, volumeProc, 1, 0);
        SendMessage(volume, TBM_SETRANGE, TRUE, MAKELONG(0, 100));
        SendMessage(volume, TBM_SETPOS, TRUE, percent);
        all = button(allId, L"全部旁通", 628, 103, 94, 33);
        add = button(addId, L"＋ 添加插件", 730, 103, 106, 33);
        for (int i = 0; i < capacity; i++) {
            int y = 158 + 55 * i, id = 100 + i * 5;
            row[i][0] = button(id, L"旁通", 391, y, 47, 41);
            row[i][1] = button(id + 1, L"打开面板", 442, y, 270, 41);
            row[i][2] = button(id + 2, L"上移", 715, y, 38, 41);
            row[i][3] = button(id + 3, L"下移", 755, y, 38, 41);
            row[i][4] = button(id + 4, L"移除", 795, y, 40, 41);
        }
        start = button(startId, L"开始耳返", 615, 557, 221, 54);
        reload();
        SetTimer(window, 1, 65, nullptr);
    }
    wstring title(int i) {
        if (i == 2)
            return modes[sel[i]];
        if (io[i].empty())
            return L"暂无可用设备";
        auto &d = io[i][sel[i]];
        return d.name + L"   ·   " + number(d.rate / 1000.) + L" kHz";
    }
    void update() {
        for (int i = 0; i < 3; i++) {
            SetWindowText(choice[i], title(i).c_str());
            EnableWindow(choice[i], !live);
        }
        EnableWindow(refresh, !live);
        EnableWindow(start, !io[0].empty() && !io[1].empty());
        EnableWindow(add, count() < capacity);
        EnableWindow(all, count() > 0);
        SetWindowText(all, rack.bypass ? L"恢复效果" : L"全部旁通");
        SetWindowText(start, live ? L"停止耳返" : L"开始耳返");
        for (int i = 0; i < capacity; i++) {
            for (auto h : row[i])
                ShowWindow(h, i < count() ? SW_SHOWNA : SW_HIDE);
            if (i >= count())
                continue;
            auto &slot = rack.slots[i];
            SetWindowText(row[i][0], slot.bypass ? L"启用" : L"旁通");
            SetWindowText(row[i][1], slot.effect->name.c_str());
            EnableWindow(row[i][2], i > 0);
            EnableWindow(row[i][3], i + 1 < count());
        }
        RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    }
    void reload() {
        for (int i = 0; i < 2; i++) {
            auto prev = io[i].empty() ? L"" : io[i][sel[i]].id;
            try {
                io[i] = devices(i ? eRender : eCapture);
            } catch (...) {
                io[i].clear();
            }
            sel[i] = 0;
            for (int j = 0; j < (int)io[i].size(); j++) {
                if (io[i][j].preferred)
                    sel[i] = j;
                if (io[i][j].id == prev) {
                    sel[i] = j;
                    break;
                }
            }
            if (io[i].empty())
                error = L"无法读取设备，请连接耳机后刷新。";
        }
        update();
    }
    void stop() {
        audio.stop();
        rack.stop();
        live = false;
        peak = 0;
    }
    void load(const fs::path &path) {
        if (path.empty() || count() >= capacity)
            return;
        SetCursor(LoadCursor(nullptr, IDC_WAIT));
        auto host = std::make_shared<vst::Host>();
        host->load(path);
        rack.append(host);
    }
    void action(int id) {
        if (busy)
            return;
        busy = true;
        error.clear();
        try {
            if (id == startId) {
                if (live)
                    stop();
                else {
                    auto &input = io[0].at(sel[0]);
                    rack.prepare(input.rate);
                    audio.start(input, io[1].at(sel[1]), (Mode)sel[2], &rack);
                    live = true;
                }
            } else if (id == refreshId && !live)
                reload();
            else if (id >= 1 && id <= 3 && !live) {
                int i = id - 1;
                auto m = CreatePopupMenu();
                for (int j = 0; j < (i == 2 ? 4 : (int)io[i].size()); j++) {
                    wstring s = i == 2 ? wstring(modes[j])
                                       : io[i][j].name + L"   ·   " + number(io[i][j].rate / 1000.) + L" kHz";
                    AppendMenu(m, MF_STRING | (sel[i] == j ? MF_CHECKED : 0), j + 1, s.c_str());
                }
                if (auto r = popup(window, choice[i], m))
                    sel[i] = r - 1;
            } else if (id == addId || id == 20) {
                if (count() < capacity)
                    load(choosePlugin(window, add, id == 20));
            } else if (id == allId) {
                rack.bypass = !rack.bypass;
                rack.publish();
            } else if (id >= 100 && id < 100 + count() * 5) {
                int index = (id - 100) / 5;
                auto &slots = rack.slots;
                auto &slot = slots[index];
                switch ((id - 100) % 5) {
                case 0:
                    slot.bypass = !slot.bypass;
                    break;
                case 1:
                    slot.effect->show(window);
                    break;
                case 2:
                    if (index)
                        std::swap(slot, slots[index - 1]);
                    break;
                case 3:
                    if (index + 1 < count())
                        std::swap(slot, slots[index + 1]);
                    break;
                case 4:
                    slots.erase(slots.begin() + index);
                    if (!count())
                        rack.bypass = false;
                    break;
                }
                rack.publish();
            }
        } catch (const wchar_t *s) {
            error = s;
        } catch (...) {
            error = L"操作失败，请检查插件文件和设备状态。";
        }
        if (!live && rack.rate)
            stop();
        SetCursor(LoadCursor(nullptr, IDC_ARROW));
        busy = false;
        update();
    }
    void tick() {
        if (busy || !live)
            return;
        if (audio.done) {
            stop();
            error = audio.error;
            update();
            return;
        }
        busy = true;
        rack.collect();
        busy = false;
        peak = std::max(peak * .87f, audio.peak.exchange(0.f));
        InvalidateRect(window, nullptr, FALSE);
        static int ticks = 0;
        if (++ticks % 8 == 0)
            for (int i = 0; i < count(); i++)
                InvalidateRect(row[i][1], nullptr, FALSE);
    }

    void drawButton(DRAWITEMSTRUCT &d) {
        Canvas c(d.hDC, scale);
        int w = (int)lround(d.rcItem.right / scale), h = (int)lround(d.rcItem.bottom / scale);
        bool disabled = (d.itemState & ODS_DISABLED) != 0, pressed = (d.itemState & ODS_SELECTED) != 0;
        DWORD color = disabled ? 0x708197 : ink;
        wchar_t label[300]{};
        GetWindowText(d.hwndItem, label, 300);
        int id = d.CtlID;
        c.g.Clear(col(white));
        if (id <= 3) {
            c.box(0, 0, w, h, 9, pressed ? 0x30445B : field);
            c.text(label, 11, 0, w - 38, h, 13, disabled ? muted : ink);
            c.text(L"⌄", w - 30, -4, 26, h, 18, muted, false, StringAlignmentCenter);
        } else if (id >= 100) {
            int i = (id - 100) / 5, op = (id - 100) % 5;
            if (i >= count())
                return;
            auto &s = rack.slots[i];
            bool on = !s.bypass && !rack.bypass;
            if (pressed)
                c.box(0, 0, w, h, 8, field);
            if (op == 0) {
                c.box(4, 10, 38, 21, 11, on ? teal : 0x43506A);
                c.box(s.bypass ? 7 : 24, 13, 15, 15, 8, on ? bg : muted);
            } else if (op == 1) {
                c.text(s.effect->name, 4, 0, w - 6, 23, 14, on ? ink : muted, true);
                wstring text = on ? L"打开面板" : L"已旁通";
                if (on && live)
                    text += L"    ·    " + number(1000. * s.effect->latency() / rack.rate) + L" ms";
                c.text(text, 4, 21, w - 6, 19, 12, on ? teal : muted);
            } else {
                c.text(op == 2   ? L"↑"
                       : op == 3 ? L"↓"
                                 : L"×",
                       0, 0, w, h, op == 4 ? 21 : 17,
                       disabled  ? 0x44536A
                       : op == 4 ? 0xDFA4B0
                                 : muted,
                       false, StringAlignmentCenter);
            }
        } else {
            bool primary = id == startId;
            DWORD fill = primary ? (live ? red : teal) : id == addId ? 0x24463F : field;
            if (id == allId && rack.bypass)
                fill = 0x3F3868;
            c.box(0, 0, w, h, primary ? 14 : 9, disabled ? 0x1C293B : pressed ? 0x508B8D : fill);
            if (!disabled)
                color = primary ? bg : id == addId ? teal : ink;
            if (primary) {
                if (live)
                    c.box(54, 21, 12, 12, 2, color);
                else {
                    PointF pts[] = {{55.f, 19.f}, {55.f, 35.f}, {68.f, 27.f}};
                    SolidBrush b(col(color));
                    c.g.FillPolygon(&b, pts, 3);
                }
            }
            c.text(label, primary ? 22 : 0, 0, primary ? w - 22 : w, h, primary ? 18 : 13, color, true,
                   StringAlignmentCenter);
        }
        if ((d.itemState & ODS_FOCUS) && !(d.itemState & ODS_NOFOCUSRECT)) {
            RECT r = d.rcItem;
            InflateRect(&r, -4, -4);
            DrawFocusRect(d.hDC, &r);
        }
    }
    void paint(HDC dc) {
        Canvas c(dc, scale);
        c.g.Clear(col(bg));
        c.text(L"Sing", 86, 10, 90, 62, 32, ink, true);
        c.box(176, 30, 1, 21, 0, 0x3E4962);
        c.text(L"人声监听", 192, 19, 130, 43, 16, muted);
        for (int i = 0; i < 65; i++) {
            double t = i * .19;
            int h = 3 + (int)(31 * pow(sin(t), 2) * (.65 + .35 * cos(t * 2.6)) * (.7 + .3 * sin(i * 1.13)));
            c.box(341 + i * 5, 41 - h / 2, 2, h, 1, i < 23 ? 0x315F65 : i < 44 ? 0x2E5266 : 0x353E65);
        }
        bool ready = live && audio.running;
        c.box(739, 23, 117, 36, 18, ready ? 0x184137 : white);
        c.box(759, 37, 8, 8, 4, ready ? teal : muted);
        c.text(ready ? L"监听中" : live ? L"启动中" : L"未启动", 778, 23, 76, 36, 14, ready ? teal : muted, true);
        c.box(24, 86, 308, 278, 18, white);
        c.text(L"音频设备", 42, 98, 165, 38, 17, ink, true);
        for (int i = 0; i < 3; i++)
            c.text(i == 0   ? L"麦克风输入"
                   : i == 1 ? L"耳机输出"
                            : L"音频模式",
                   43, 135 + i * 71, 200, 26, 13, muted);
        c.box(24, 380, 308, 142, 18, white);
        c.text(L"耳返音量", 42, 391, 144, 38, 17, ink, true);
        c.text(std::to_wstring(percent) + L"%", 202, 391, 111, 38, 18, teal, true, StringAlignmentFar);
        float db = peak > 0 ? 20 * log10f(peak) : -100;
        c.text(L"输入电平", 43, 464, 130, 26, 12, muted);
        c.text(db <= -60 ? L"— dB" : number(db) + L" dB", 205, 464, 107, 26, 12, muted, false,
               StringAlignmentFar);
        for (int i = 0; i < 45; i++)
            c.box(44 + 6 * i, 493, 4, 10, 2,
                  db > -60 + i * 60. / 45 ? (i >= 42   ? red
                                             : i >= 36 ? 0xFFD386
                                                       : teal)
                                          : 0x314057);
        c.box(348, 86, 508, 436, 18, white);
        c.text(L"效果链", 367, 100, 92, 38, 18, ink, true);
        c.text(std::to_wstring(count()) + L" / " + std::to_wstring(capacity), 443, 101, 86, 36, 14, muted);
        c.box(368, 146, 468, 1, 0, light);
        if (!count()) {
            for (int i = 0; i < 13; i++) {
                int h[] = {10, 24, 48, 27, 59, 82, 41, 64, 30, 49, 26, 18, 9};
                c.box(540 + i * 10, 252 - h[i] / 2, 6, h[i], 3, i < 5 ? teal : i < 8 ? 0x58BBDD : accent);
            }
            c.text(L"当前为原声直通", 365, 309, 474, 40, 21, ink, true, StringAlignmentCenter);
            c.text(L"添加 VST3 效果器，按从上到下的顺序处理人声", 365, 352, 474, 27, 14, muted, false,
                   StringAlignmentCenter);
            c.text(L"降噪    /    均衡    /    混响    /    延迟", 365, 396, 474, 30, 14, accent, false,
                   StringAlignmentCenter);
        } else
            for (int i = 0; i < count(); i++) {
                c.text(std::to_wstring(i + 1), 362, 158 + 55 * i, 30, 41, 13, muted, true, StringAlignmentCenter);
                if (i)
                    c.box(368, 151 + i * 55, 468, 1, 0, light);
            }
        c.text(count() ? L"点击名称调参    ·    ↑ ↓ 排序    ·    × 移除"
                       : L"Ctrl + O  从文件添加    ·    仅加载可信插件",
               367, 484, 472, 27, 12, muted, false, StringAlignmentCenter);
        c.box(24, 538, 832, 92, 18, white);
        if (!error.empty())
            c.text(error, 42, 557, 563, 55, 14, red, true);
        else {
            wstring periods = L"—", latency = L"0 ms", glitches = L"—";
            if (ready) {
                periods = number(1000. * audio.inPeriod / io[0][sel[0]].rate) + L" / " +
                          number(1000. * audio.outPeriod / io[1][sel[1]].rate) + L" ms";
                latency = number(1000. * rack.latency() / rack.rate) + L" ms";
                glitches = std::to_wstring(audio.xruns.load());
            } else if (count() && !rack.bypass)
                latency = L"待启动";
            auto metric = [&](int x, int w, const wchar_t *label, const wstring &value, DWORD color) {
                c.text(label, x, 551, w, 27, 13, muted, false, StringAlignmentCenter);
                c.text(value, x, 577, w, 36, 18, color, true, StringAlignmentCenter);
            };
            metric(30, 199, L"输入 / 输出周期", periods, ink);
            metric(235, 184, L"插件额外延迟", latency, teal);
            metric(421, 166, L"断流次数", glitches, ready && audio.xruns ? red : ink);
            for (int x : {230, 419})
                c.box(x, 564, 1, 40, 0, light);
        }
        if (logo)
            DrawIconEx(dc, px(21), px(13), logo, px(56), px(56), 0, nullptr, DI_NORMAL);
    }
    void close() {
        busy = true;
        KillTimer(window, 1);
        stop();
        rack.slots.clear();
        DestroyWindow(window);
        if (logo)
            DestroyIcon(logo);
    }
};
inline App app;
inline LRESULT CALLBACK panelProc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    if (msg == WM_CLOSE) {
        ShowWindow(w, SW_HIDE);
        return 0;
    }
    return DefWindowProc(w, msg, a, b);
}
inline LRESULT CALLBACK proc(HWND w, UINT msg, WPARAM a, LPARAM b) {
    switch (msg) {
    case WM_CREATE:
        app.init(w);
        return 0;
    case WM_COMMAND:
        if (HIWORD(a) == BN_CLICKED)
            app.action(LOWORD(a));
        return 0;
    case WM_HSCROLL:
        app.percent = (int)SendMessage(app.volume, TBM_GETPOS, 0, 0);
        app.audio.gain = app.percent / 100.f;
        InvalidateRect(w, nullptr, FALSE);
        return 0;

    case WM_TIMER:
        app.tick();
        return 0;
    case WM_DRAWITEM:
        app.drawButton(*(DRAWITEMSTRUCT *)b);
        return TRUE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        auto dc = BeginPaint(w, &ps);
        auto mem = CreateCompatibleDC(dc);
        auto bmp = CreateCompatibleBitmap(dc, app.px(width), app.px(height));
        auto old = SelectObject(mem, bmp);
        app.paint(mem);
        BitBlt(dc, 0, 0, app.px(width), app.px(height), mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(w, &ps);
        return 0;
    }
    case WM_CLOSE:
        if (!app.busy)
            app.close();
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProc(w, msg, a, b);
}
} // namespace ui
