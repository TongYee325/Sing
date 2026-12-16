#include <windows.h>
#include "ui.hpp"

int run(HINSTANCE instance, const wchar_t *cmd) {
    using namespace ui;
    WNDCLASS wc{};
    wc.hInstance = instance;
    wc.lpfnWndProc = panelProc;
    wc.lpszClassName = L"SingEditor";
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(instance, MAKEINTRESOURCE(101));
    RegisterClass(&wc);
    wc.lpfnWndProc = proc;
    wc.lpszClassName = L"SingMonitor";
    RegisterClass(&wc);
    RECT work{};
    SystemParametersInfo(SPI_GETWORKAREA, 0, &work, 0);
    app.scale = std::min(GetDpiForSystem() / 96.f, (work.bottom - work.top - 62) / float(height));
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    RECT rect{0, 0, app.px(width), app.px(height)};
    AdjustWindowRect(&rect, style, FALSE);
    auto w = CreateWindow(wc.lpszClassName, L"Sing  ·  练歌耳返", style,
                          (work.right + work.left - rect.right + rect.left) / 2,
                          (work.bottom + work.top - rect.bottom + rect.top) / 2, rect.right - rect.left,
                          rect.bottom - rect.top, nullptr, nullptr, instance, nullptr);
    if (!w)
        return 1;
    if (!wcscmp(cmd, L"--test") || !wcsncmp(cmd, L"--test ", 7)) {
        SetErrorMode(SEM_NOGPFAULTERRORBOX);
        int result = diagnostics(w);
        app.close();
        return result;
    }
    ShowWindow(w, SW_SHOWNORMAL);
    UpdateWindow(w);
    MSG msg{};
    while (GetMessage(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == WM_KEYDOWN && msg.wParam == 'O' && (GetKeyState(VK_CONTROL) & 0x8000) &&
            (msg.hwnd == w || IsChild(w, msg.hwnd))) {
            app.action(20);
            continue;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE && app.live && !app.busy) {
            app.action(startId);
            continue;
        }
        if ((msg.hwnd == w || IsChild(w, msg.hwnd)) && IsDialogMessage(w, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }
    return 0;
}
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR cmd, int) {
    SetProcessDPIAware();
    OleInitialize(nullptr);
    InitCommonControls();
    Gdiplus::GdiplusStartupInput gs;
    ULONG_PTR cookie{};
    Gdiplus::GdiplusStartup(&cookie, &gs, nullptr);
    int result = run(instance, cmd);
    Gdiplus::GdiplusShutdown(cookie);
    OleUninitialize();
    return result;
}
