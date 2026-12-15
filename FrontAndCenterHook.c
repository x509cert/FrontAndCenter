#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "TaskbarClick.h"

__declspec(dllexport) LRESULT CALLBACK MinimizeHookProc(int code, WPARAM wp, LPARAM lp)
{
    WORD command = LOWORD(lp);
    if (code == HCBT_MINMAX &&
        (command == SW_MINIMIZE || command == SW_SHOWMINIMIZED || command == SW_SHOWMINNOACTIVE)) {
        HWND hwnd = (HWND)wp;
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, TASKBAR_CLICK_MAPPING);
        HWND coordinator = NULL;
        if (mapping) {
            TASKBAR_CLICK_STATE *state = (TASKBAR_CLICK_STATE *)MapViewOfFile(
                mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(TASKBAR_CLICK_STATE));
            if (state) {
                LONG ticket = InterlockedCompareExchange(&state->pending, 0, 0);
                if (ticket && state->enabled && state->foreground == HandleToUlong(hwnd) &&
                    GetTickCount() - state->time <= TASKBAR_CLICK_TIMEOUT &&
                    hwnd == GetForegroundWindow() && !IsIconic(hwnd) &&
                    InterlockedCompareExchange(&state->pending, 0, ticket) == ticket)
                    coordinator = (HWND)UlongToHandle(state->coordinator);
                UnmapViewOfFile(state);
            }
            CloseHandle(mapping);
        }
        if (coordinator && PostMessageW(coordinator, WM_TASKBAR_MAXIMIZE, (WPARAM)hwnd, 0))
            return 1;
    }
    return CallNextHookEx(NULL, code, wp, lp);
}
