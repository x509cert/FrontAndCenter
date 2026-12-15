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
    if (code == HCBT_MINMAX &&
        ((int)lp == SW_MINIMIZE || (int)lp == SW_SHOWMINIMIZED || (int)lp == SW_SHOWMINNOACTIVE)) {
        HWND hwnd = (HWND)wp;
        HANDLE mapping = OpenFileMappingW(FILE_MAP_READ | FILE_MAP_WRITE, FALSE, TASKBAR_CLICK_MAPPING);
        BOOL block = FALSE;
        HWND coordinator = NULL;
        if (mapping) {
            TASKBAR_CLICK_STATE *state = (TASKBAR_CLICK_STATE *)MapViewOfFile(
                mapping, FILE_MAP_READ | FILE_MAP_WRITE, 0, 0, sizeof(TASKBAR_CLICK_STATE));
            if (state) {
                LONG ticket = InterlockedCompareExchange(&state->pending, 0, 0);
                if (ticket && state->enabled && state->foreground == HandleToUlong(hwnd) &&
                    GetTickCount() - state->time <= TASKBAR_CLICK_TIMEOUT && !IsIconic(hwnd)) {
                    block = InterlockedCompareExchange(&state->pending, 0, ticket) == ticket;
                    if (block)
                        coordinator = (HWND)UlongToHandle(state->coordinator);
                }
                UnmapViewOfFile(state);
            }
            CloseHandle(mapping);
        }
        if (block) {
            PostMessageW(coordinator, WM_TASKBAR_MAXIMIZE, (WPARAM)hwnd, 0);
            return 1;
        }
    }
    return CallNextHookEx(NULL, code, wp, lp);
}
