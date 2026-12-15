/*
 * FrontAndCenter.c - Tray utility: clicking an active app's taskbar icon
 * maximizes its window; other minimize actions work normally.
 *
 * Tray menu (right-click):
 *   [x] Maximize active window on taskbar click   (double-click tray icon toggles)
 *   [ ] Center window when activated
 *   [ ] Start with Windows
 *       Exit
 *
 * Settings: HKCU\Software\FrontAndCenter
 *
 * Build: build.cmd (keep the generated hook DLLs and helper EXE beside the app).
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shellapi.h>
#include <wchar.h>
#include "resource.h"
#include "TaskbarClick.h"

#define APP_NAME        L"FrontAndCenter"
#define REG_KEY         L"Software\\FrontAndCenter"
#define RUN_KEY         L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"

#define WM_TRAY         (WM_APP + 1)
#define WM_DO_CENTER    (WM_APP + 3)

#define ID_TRAY         1
#define IDM_ENABLE      100
#define IDM_CENTER      101
#define IDM_STARTUP     102
#define IDM_EXIT        103

static HWND           g_hwnd;
static HWINEVENTHOOK  g_hookFg;
static HHOOK          g_hookCbt;
static HHOOK          g_hookMouse;
static HHOOK          g_hookKeyboard;
static HMODULE        g_hookModule;
static HANDLE         g_clickMapping;
static TASKBAR_CLICK_STATE *g_clickState;
static LONG           g_clickTicket;
static PROCESS_INFORMATION g_hookHosts[2];
static BOOL           g_enabled = TRUE;
static BOOL           g_center  = FALSE;
static UINT           g_msgTaskbarCreated;
static NOTIFYICONDATAW g_nid;

/* ---------------- settings ---------------- */

static DWORD RegReadDword(LPCWSTR name, DWORD def)
{
    DWORD v = 0, cb = sizeof(v);
    if (RegGetValueW(HKEY_CURRENT_USER, REG_KEY, name, RRF_RT_REG_DWORD, NULL, &v, &cb) == ERROR_SUCCESS)
        return v;
    return def;
}

static void RegWriteDword(LPCWSTR name, DWORD v)
{
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, REG_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, name, 0, REG_DWORD, (const BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
}

static BOOL StartupIsEnabled(void)
{
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, APP_NAME, RRF_RT_REG_SZ, NULL, NULL, NULL) == ERROR_SUCCESS;
}

static void StartupSet(BOOL on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS)
        return;
    if (on) {
        WCHAR path[MAX_PATH], cmd[MAX_PATH + 3];
        DWORD n = GetModuleFileNameW(NULL, path, MAX_PATH);
        if (n && n < MAX_PATH) {
            wsprintfW(cmd, L"\"%s\"", path);
            RegSetValueExW(k, APP_NAME, 0, REG_SZ, (const BYTE *)cmd,
                           (DWORD)((lstrlenW(cmd) + 1) * sizeof(WCHAR)));
        }
    } else {
        RegDeleteValueW(k, APP_NAME);
    }
    RegCloseKey(k);
}

/* ---------------- window filtering ---------------- */

static BOOL IsEligible(HWND hwnd)
{
    WCHAR cls[64];
    LONG_PTR style, ex;

    if (!hwnd || !IsWindow(hwnd)) return FALSE;
    if (hwnd == g_hwnd || hwnd == GetShellWindow()) return FALSE;
    if (GetAncestor(hwnd, GA_ROOT) != hwnd) return FALSE;

    style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    ex    = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (!(style & WS_VISIBLE)) return FALSE;
    if (ex & WS_EX_TOOLWINDOW) return FALSE;

    if (GetClassNameW(hwnd, cls, ARRAYSIZE(cls))) {
        if (!lstrcmpW(cls, L"Shell_TrayWnd") || !lstrcmpW(cls, L"Shell_SecondaryTrayWnd") ||
            !lstrcmpW(cls, L"Progman") || !lstrcmpW(cls, L"WorkerW"))
            return FALSE;
    }
    return TRUE;
}

/* ---------------- actions ---------------- */

static void MaximizeWindow(HWND hwnd)
{
    RECT rect;
    MONITORINFO mi;

    if (IsIconic(hwnd) || IsZoomed(hwnd)) return;
    if (!(GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_MAXIMIZEBOX)) return;
    mi.cbSize = sizeof(mi);
    if (GetWindowRect(hwnd, &rect) &&
        GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi) &&
        rect.left <= mi.rcMonitor.left && rect.top <= mi.rcMonitor.top &&
        rect.right >= mi.rcMonitor.right && rect.bottom >= mi.rcMonitor.bottom)
        return;
    ShowWindowAsync(hwnd, SW_MAXIMIZE);
}

static void CenterWindow(HWND hwnd)
{
    RECT wr, area;
    MONITORINFO mi;
    int w, h, x, y;

    if ((GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) != WS_CAPTION) return;
    if (IsIconic(hwnd) || IsZoomed(hwnd)) return;
    if (!GetWindowRect(hwnd, &wr)) return;

    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi)) return;
    area = mi.rcWork;

    w = wr.right - wr.left;
    h = wr.bottom - wr.top;
    if (w >= area.right - area.left || h >= area.bottom - area.top) return;

    x = area.left + ((area.right - area.left) - w) / 2;
    y = area.top  + ((area.bottom - area.top) - h) / 2;
    if (x == wr.left && y == wr.top) return;

    SetWindowPos(hwnd, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

/* ---------------- taskbar input and window hooks ---------------- */

static BOOL IsTaskbarPoint(POINT point)
{
    HWND root = GetAncestor(WindowFromPoint(point), GA_ROOT);
    HWND tray;
    WCHAR cls[64];
    RECT rect;
    if (!GetClassNameW(root, cls, ARRAYSIZE(cls))) return FALSE;
    if (lstrcmpW(cls, L"Shell_TrayWnd") && lstrcmpW(cls, L"Shell_SecondaryTrayWnd"))
        return FALSE;
    tray = FindWindowExW(root, NULL, L"TrayNotifyWnd", NULL);
    if (tray && GetWindowRect(tray, &rect) && PtInRect(&rect, point))
        return FALSE;
    return TRUE;
}

static LRESULT CALLBACK MouseHookProc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && g_clickState) {
        const MSLLHOOKSTRUCT *mouse = (const MSLLHOOKSTRUCT *)lp;
        if (wp == WM_LBUTTONDOWN || wp == WM_RBUTTONDOWN ||
            wp == WM_MBUTTONDOWN || wp == WM_XBUTTONDOWN) {
            InterlockedExchange(&g_clickState->pending, 0);
            if (wp == WM_LBUTTONDOWN && g_enabled &&
                !(GetAsyncKeyState(VK_SHIFT) & 0x8000) &&
                !(GetAsyncKeyState(VK_CONTROL) & 0x8000) &&
                !(GetAsyncKeyState(VK_MENU) & 0x8000) &&
                !(GetAsyncKeyState(VK_LWIN) & 0x8000) &&
                !(GetAsyncKeyState(VK_RWIN) & 0x8000) &&
                IsTaskbarPoint(mouse->pt)) {
                HWND foreground = GetForegroundWindow();
                if (IsEligible(foreground) && !IsIconic(foreground)) {
                    LONG ticket = InterlockedIncrement(&g_clickTicket);
                    if (ticket <= 0) {
                        InterlockedExchange(&g_clickTicket, 1);
                        ticket = 1;
                    }
                    g_clickState->foreground = HandleToUlong(foreground);
                    g_clickState->time = mouse->time;
                    InterlockedExchange(&g_clickState->pending, ticket);
                }
            }
        } else if (wp == WM_LBUTTONUP && g_clickState->pending) {
            if (IsTaskbarPoint(mouse->pt))
                g_clickState->time = mouse->time;
            else
                InterlockedExchange(&g_clickState->pending, 0);
        }
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

static LRESULT CALLBACK KeyboardHookProc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && g_clickState)
        InterlockedExchange(&g_clickState->pending, 0);
    return CallNextHookEx(NULL, code, wp, lp);
}

static BOOL SiblingPath(WCHAR *path, DWORD count, LPCWSTR name)
{
    DWORD length = GetModuleFileNameW(NULL, path, count);
    WCHAR *base;
    if (!length || length >= count) return FALSE;
    base = wcsrchr(path, L'\\');
    if (!base || (size_t)(base - path) + 1 + lstrlenW(name) + 1 > count) return FALSE;
    lstrcpyW(base + 1, name);
    return TRUE;
}

static BOOL InstallMinimizeGuard(void)
{
    WCHAR path[MAX_PATH];
    HOOKPROC proc;
#if defined(_M_ARM64) || defined(__aarch64__)
    LPCWSTR name = L"FrontAndCenterTaskbarHook-v2-arm64.dll";
#elif defined(_WIN64)
    LPCWSTR name = L"FrontAndCenterTaskbarHook-v2-x64.dll";
#else
    LPCWSTR name = L"FrontAndCenterTaskbarHook-v2-x86.dll";
#endif
    if (g_hookCbt) return TRUE;
    if (!SiblingPath(path, ARRAYSIZE(path), name)) return FALSE;
    g_hookModule = LoadLibraryExW(path, NULL,
                                 LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!g_hookModule) return FALSE;
    proc = (HOOKPROC)GetProcAddress(g_hookModule, "MinimizeHookProc");
    if (proc)
        g_hookCbt = SetWindowsHookExW(WH_CBT, proc, g_hookModule, 0);
    if (!g_hookCbt) {
        FreeLibrary(g_hookModule);
        g_hookModule = NULL;
        return FALSE;
    }
    return TRUE;
}

static int RunHookHost(DWORD parentId)
{
    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parentId);
    MSG msg;
    BOOL running = TRUE;
    if (!parent) return 1;
    if (!InstallMinimizeGuard()) {
        CloseHandle(parent);
        return 1;
    }
    PeekMessageW(&msg, NULL, 0, 0, PM_NOREMOVE);
    while (running && MsgWaitForMultipleObjects(1, &parent, FALSE, INFINITE, QS_ALLINPUT) == WAIT_OBJECT_0 + 1) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                running = FALSE;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    UnhookWindowsHookEx(g_hookCbt);
    FreeLibrary(g_hookModule);
    CloseHandle(parent);
    return 0;
}

static BOOL StartHookHost(LPCWSTR name, PROCESS_INFORMATION *host)
{
    WCHAR path[MAX_PATH], command[MAX_PATH + 64];
    STARTUPINFOW si;
    DWORD exitCode;
    if (!SiblingPath(path, ARRAYSIZE(path), name)) return FALSE;
    wsprintfW(command, L"\"%s\" --hook-host %lu", path, GetCurrentProcessId());
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessW(path, command, NULL, NULL, FALSE, 0, NULL, NULL, &si, host))
        return FALSE;
    CloseHandle(host->hThread);
    host->hThread = NULL;
    return WaitForInputIdle(host->hProcess, 5000) == 0 &&
           GetExitCodeProcess(host->hProcess, &exitCode) && exitCode == STILL_ACTIVE;
}

static BOOL StartHookHosts(void)
{
    typedef BOOL (WINAPI *IsWow64Process2Proc)(HANDLE, USHORT *, USHORT *);
    IsWow64Process2Proc query = (IsWow64Process2Proc)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2");
    USHORT processMachine, nativeMachine;
    if (!query || !query(GetCurrentProcess(), &processMachine, &nativeMachine)) return FALSE;
#if defined(_WIN64)
    if (!StartHookHost(L"FrontAndCenter-x86.exe", &g_hookHosts[0])) return FALSE;
#endif
#if !defined(_M_ARM64) && !defined(__aarch64__)
    if (nativeMachine == IMAGE_FILE_MACHINE_ARM64)
        return StartHookHost(L"FrontAndCenter-arm64.exe", &g_hookHosts[1]);
#else
    if (nativeMachine == IMAGE_FILE_MACHINE_ARM64)
        return StartHookHost(L"FrontAndCenter.exe", &g_hookHosts[1]);
#endif
    return TRUE;
}

static void CALLBACK WinEventProc(HWINEVENTHOOK hook, DWORD ev, HWND hwnd,
                                  LONG idObject, LONG idChild, DWORD thread, DWORD time)
{
    (void)hook; (void)thread; (void)time;
    if (idObject != OBJID_WINDOW || idChild != CHILDID_SELF) return;
    if (ev == EVENT_SYSTEM_FOREGROUND && g_clickState &&
        g_clickState->foreground != HandleToUlong(hwnd))
        InterlockedExchange(&g_clickState->pending, 0);
    if (!IsEligible(hwnd)) return;

    if (ev == EVENT_SYSTEM_FOREGROUND && g_center)
        PostMessageW(g_hwnd, WM_DO_CENTER, (WPARAM)hwnd, 0);
}

static BOOL InstallHooks(HWND owner)
{
    g_clickMapping = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0,
                                       sizeof(TASKBAR_CLICK_STATE), TASKBAR_CLICK_MAPPING);
    if (!g_clickMapping) return FALSE;
    g_clickState = (TASKBAR_CLICK_STATE *)MapViewOfFile(g_clickMapping, FILE_MAP_READ | FILE_MAP_WRITE,
                                                      0, 0, sizeof(TASKBAR_CLICK_STATE));
    if (!g_clickState) return FALSE;
    ZeroMemory(g_clickState, sizeof(*g_clickState));
    g_clickState->coordinator = HandleToUlong(owner);
    InterlockedExchange(&g_clickState->enabled, g_enabled);
    g_hookMouse = SetWindowsHookExW(WH_MOUSE_LL, MouseHookProc, GetModuleHandleW(NULL), 0);
    g_hookKeyboard = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardHookProc, GetModuleHandleW(NULL), 0);
    if (!g_hookMouse || !g_hookKeyboard) return FALSE;
    if (!InstallMinimizeGuard() || !StartHookHosts())
        return FALSE;
    if (!g_hookFg)
        g_hookFg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
                                   NULL, WinEventProc, 0, 0,
                                   WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    return g_hookFg != NULL;
}

static void RemoveHooks(void)
{
    size_t i;
    if (g_clickState) {
        InterlockedExchange(&g_clickState->pending, 0);
        InterlockedExchange(&g_clickState->enabled, FALSE);
    }
    if (g_hookMouse) { UnhookWindowsHookEx(g_hookMouse); g_hookMouse = NULL; }
    if (g_hookKeyboard) { UnhookWindowsHookEx(g_hookKeyboard); g_hookKeyboard = NULL; }
    if (g_hookFg)  { UnhookWinEvent(g_hookFg);  g_hookFg  = NULL; }
    if (g_hookCbt) { UnhookWindowsHookEx(g_hookCbt); g_hookCbt = NULL; }
    if (g_hookModule) { FreeLibrary(g_hookModule); g_hookModule = NULL; }
    for (i = 0; i < ARRAYSIZE(g_hookHosts); ++i) {
        PROCESS_INFORMATION *host = &g_hookHosts[i];
        if (host->hProcess) {
            PostThreadMessageW(host->dwThreadId, WM_QUIT, 0, 0);
            WaitForSingleObject(host->hProcess, 1000);
            CloseHandle(host->hProcess);
            ZeroMemory(host, sizeof(*host));
        }
    }
    if (g_clickState) { UnmapViewOfFile(g_clickState); g_clickState = NULL; }
    if (g_clickMapping) { CloseHandle(g_clickMapping); g_clickMapping = NULL; }
}

/* ---------------- tray ---------------- */

static void TrayUpdate(DWORD msg)
{
    g_nid.hIcon = (HICON)LoadImageW(GetModuleHandleW(NULL),
                                  MAKEINTRESOURCEW(g_enabled ? IDI_FRONTANDCENTER : IDI_FRONTANDCENTER_DISABLED),
                                  IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                  LR_SHARED);
    lstrcpynW(g_nid.szTip, g_enabled ? L"FrontAndCenter: ON" : L"FrontAndCenter: OFF",
              ARRAYSIZE(g_nid.szTip));
    Shell_NotifyIconW(msg, &g_nid);
}

static void TrayAdd(HWND hwnd)
{
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = hwnd;
    g_nid.uID              = ID_TRAY;
    g_nid.uFlags           = NIF_ICON | NIF_TIP | NIF_MESSAGE;
    g_nid.uCallbackMessage = WM_TRAY;
    TrayUpdate(NIM_ADD);
}

static void SetEnabled(BOOL on)
{
    g_enabled = on;
    if (g_clickState) {
        InterlockedExchange(&g_clickState->pending, 0);
        InterlockedExchange(&g_clickState->enabled, on);
    }
    RegWriteDword(L"Enabled", on);
    TrayUpdate(NIM_MODIFY);
}

static void ShowMenu(HWND hwnd)
{
    POINT pt;
    HMENU m = CreatePopupMenu();
    if (!m) return;

    AppendMenuW(m, MF_STRING | (g_enabled ? MF_CHECKED : 0), IDM_ENABLE,  L"Maximize active window on taskbar click");
    AppendMenuW(m, MF_STRING | (g_center  ? MF_CHECKED : 0), IDM_CENTER,  L"Center window when activated");
    AppendMenuW(m, MF_STRING | (StartupIsEnabled() ? MF_CHECKED : 0), IDM_STARTUP, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"Exit");

    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);  /* required so the menu dismisses properly */
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, NULL);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
}

/* ---------------- window proc ---------------- */

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_CREATE:
        if (!InstallHooks(hwnd)) {
            MessageBoxW(hwnd, L"Cannot install window hooks. Keep all generated hook DLLs and helper EXEs beside FrontAndCenter.exe.",
                        APP_NAME, MB_OK | MB_ICONERROR);
            return -1;
        }
        TrayAdd(hwnd);
        return 0;

    case WM_TRAY:
        switch (LOWORD(lp)) {
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU: ShowMenu(hwnd);           break;
        case WM_LBUTTONDBLCLK: SetEnabled(!g_enabled); break;
        }
        return 0;

    case WM_TASKBAR_MAXIMIZE: {
        HWND target = (HWND)wp;
        if (g_enabled && target == GetForegroundWindow() && IsEligible(target))
            MaximizeWindow(target);
        return 0;
    }

    case WM_DO_CENTER:
        if (g_center && IsWindow((HWND)wp)) CenterWindow((HWND)wp);
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDM_ENABLE:  SetEnabled(!g_enabled); break;
        case IDM_CENTER:  g_center = !g_center; RegWriteDword(L"Center", g_center); break;
        case IDM_STARTUP: StartupSet(!StartupIsEnabled()); break;
        case IDM_EXIT:    DestroyWindow(hwnd); break;
        }
        return 0;

    case WM_DESTROY:
        RemoveHooks();
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;
    }

    if (msg == g_msgTaskbarCreated && msg != 0) {  /* Explorer restarted */
        TrayAdd(hwnd);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

/* ---------------- entry ---------------- */

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE hPrev, PWSTR cmd, int show)
{
    WNDCLASSEXW wc;
    MSG m;
    HANDLE mtx;
    (void)hPrev; (void)show;

    if (!wcsncmp(cmd, L"--hook-host ", 12))
        return RunHookHost(wcstoul(cmd + 12, NULL, 10));

    SetProcessDPIAware();
    mtx = CreateMutexW(NULL, TRUE, L"Local\\FrontAndCenter_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    g_enabled = RegReadDword(L"Enabled", 1) != 0;
    g_center  = RegReadDword(L"Center", 0) != 0;
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    ZeroMemory(&wc, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hIcon         = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_FRONTANDCENTER));
    wc.hIconSm       = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(IDI_FRONTANDCENTER),
                                       IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                       LR_SHARED);
    wc.lpszClassName = L"FrontAndCenterWnd";
    if (!RegisterClassExW(&wc)) return 1;

    /* Hidden top-level window (not message-only, so it receives TaskbarCreated). */
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, wc.lpszClassName, APP_NAME, WS_POPUP,
                             0, 0, 0, 0, NULL, NULL, hInst, NULL);
    if (!g_hwnd) {
        RemoveHooks();
        return 1;
    }

    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    if (mtx) { ReleaseMutex(mtx); CloseHandle(mtx); }
    return (int)m.wParam;
}
