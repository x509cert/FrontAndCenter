#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

__declspec(dllexport) LRESULT CALLBACK MinimizeHookProc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HCBT_MINMAX &&
        ((int)lp == SW_MINIMIZE || (int)lp == SW_SHOWMINIMIZED || (int)lp == SW_SHOWMINNOACTIVE)) {
        HWND hwnd = (HWND)wp;
        LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        DWORD enabled = 1, size = sizeof(enabled);

        if (!IsIconic(hwnd) && GetAncestor(hwnd, GA_ROOT) == hwnd &&
            (style & (WS_VISIBLE | WS_CAPTION)) == (WS_VISIBLE | WS_CAPTION) &&
            !(ex & WS_EX_TOOLWINDOW)) {
            RegGetValueW(HKEY_CURRENT_USER, L"Software\\FrontAndCenter", L"Enabled",
                         RRF_RT_REG_DWORD, NULL, &enabled, &size);
            if (enabled)
                return 1;
        }
    }
    return CallNextHookEx(NULL, code, wp, lp);
}
