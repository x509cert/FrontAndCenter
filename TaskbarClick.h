#define TASKBAR_CLICK_MAPPING L"Local\\FrontAndCenter_TaskbarClick_v2"
#define TASKBAR_CLICK_TIMEOUT 500
#define WM_TASKBAR_MAXIMIZE (WM_APP + 2)

/* Keep this layout identical in x86, x64, and ARM64 processes. */
typedef struct {
    volatile LONG enabled;
    volatile LONG pending;
    DWORD foreground;
    DWORD time;
    DWORD coordinator;
} TASKBAR_CLICK_STATE;
