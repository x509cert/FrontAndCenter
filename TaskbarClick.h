#define TASKBAR_CLICK_MAPPING L"Local\\FrontAndCenter_TaskbarClick_v1"
#define TASKBAR_CLICK_TIMEOUT 500

typedef struct {
    volatile LONG enabled;
    volatile LONG pending;
    DWORD foreground;
    DWORD time;
} TASKBAR_CLICK_STATE;
