// ============================================================================
//  Valorant External - Triggerbot (Red) + Aimbot (Red) in ONE file
//  File name: triggerbot.cpp
//  Keys: F8 = Triggerbot, F9 = Aimbot, F10 = Quit
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif

#include <windows.h>
#include <mmsystem.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <cmath>

#ifdef _MSC_VER
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "ole32.lib")
#endif

// -------------------- Interception API --------------------
#define INTERCEPTION_MAX_KEYBOARD 10
#define INTERCEPTION_MAX_MOUSE    10
#define INTERCEPTION_MOUSE(i)     (INTERCEPTION_MAX_KEYBOARD + (i) + 1)

typedef void* InterceptionContext;
typedef int   InterceptionDevice;

enum {
    INTERCEPTION_MOUSE_LEFT_BUTTON_DOWN = 0x001,
    INTERCEPTION_MOUSE_LEFT_BUTTON_UP   = 0x002
};

typedef struct {
    unsigned short state;
    unsigned short flags;
    short          rolling;
    int            x;
    int            y;
    unsigned int   information;
} InterceptionMouseStroke;

typedef char InterceptionStroke[sizeof(InterceptionMouseStroke)];

typedef InterceptionContext (*PFN_create_context)(void);
typedef void                (*PFN_destroy_context)(InterceptionContext);
typedef int                 (*PFN_send)(InterceptionContext, InterceptionDevice, const InterceptionStroke*, unsigned int);
typedef unsigned int        (*PFN_get_hardware_id)(InterceptionContext, InterceptionDevice, void*, unsigned int);

static PFN_create_context  ic_create_context  = nullptr;
static PFN_destroy_context ic_destroy_context = nullptr;
static PFN_send            ic_send            = nullptr;
static PFN_get_hardware_id ic_get_hardware_id = nullptr;

static bool loadInterception(void) {
    HMODULE dll = LoadLibraryA("interception.dll");
    if (!dll) {
        char exePath[MAX_PATH] = {0};
        DWORD n = GetModuleFileNameA(nullptr, exePath, MAX_PATH);
        if (n > 0) {
            char* slash = strrchr(exePath, '\\');
            if (slash) {
                strcpy(slash + 1, "interception.dll");
                dll = LoadLibraryA(exePath);
            }
        }
    }
    if (!dll) {
        printf("ERROR: cannot load interception.dll (x64).\n");
        printf("       Copy interception.dll from Interception\\library\\x64\\ next to triggerbot.exe\n");
        return false;
    }
    ic_create_context  = reinterpret_cast<PFN_create_context>(GetProcAddress(dll, "interception_create_context"));
    ic_destroy_context = reinterpret_cast<PFN_destroy_context>(GetProcAddress(dll, "interception_destroy_context"));
    ic_send            = reinterpret_cast<PFN_send>(GetProcAddress(dll, "interception_send"));
    ic_get_hardware_id = reinterpret_cast<PFN_get_hardware_id>(GetProcAddress(dll, "interception_get_hardware_id"));
    if (!ic_create_context || !ic_destroy_context || !ic_send || !ic_get_hardware_id) {
        printf("ERROR: interception.dll missing expected functions (use x64 build).\n");
        return false;
    }
    return true;
}

// -------------------- Globals --------------------
static InterceptionContext g_ctx      = nullptr;
static InterceptionDevice  g_mouse    = 0;
static HDC                 g_screenDC = nullptr;
static HWND                g_fgHwnd   = nullptr;
static bool                g_fgIsVal  = false;

// Aimbot off-screen buffer (large)
static HDC                 g_aimMemDC = nullptr;
static HBITMAP             g_aimDib   = nullptr;
static HGDIOBJ             g_aimOldBmp = nullptr;
static void*               g_aimBits  = nullptr;
static const int           AIM_SCAN_SIZE = 301; // 150*2+1

static uint32_t            g_rng   = 0x1234567u;
static int                 g_shots = 0;

static uint32_t nextRand(void) {
    g_rng ^= g_rng << 13;
    g_rng ^= g_rng >> 17;
    g_rng ^= g_rng << 5;
    return g_rng;
}

static int randRange(int lo, int hi) {
    return lo + (int)(nextRand() % (uint32_t)(hi - lo + 1));
}

static inline bool isRedPixel(int r, int g, int b, int tol = 60) {
    return std::abs(r - 255) <= tol && std::abs(g - 0) <= tol && std::abs(b - 0) <= tol;
}

static void crosshairCenter(int& cx, int& cy) {
    cx = GetSystemMetrics(SM_CXSCREEN) / 2;
    cy = GetSystemMetrics(SM_CYSCREEN) / 2;
}

static bool isValorantForeground(void) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    if (fg == g_fgHwnd) return g_fgIsVal;

    g_fgHwnd = fg;
    g_fgIsVal = false;

    char title[256] = {0};
    GetWindowTextA(fg, title, sizeof(title) - 1);
    if (strstr(title, "VALORANT") != nullptr) {
        g_fgIsVal = true;
        return true;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid != 0) {
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (h) {
            char path[MAX_PATH] = {0};
            DWORD len = MAX_PATH;
            if (QueryFullProcessImageNameA(h, 0, path, &len)) {
                const char* exe = strrchr(path, '\\');
                exe = exe ? exe + 1 : path;
                if (std::strcmp(exe, "VALORANT-Win64-Shipping.exe") == 0)
                    g_fgIsVal = true;
            }
            CloseHandle(h);
        }
    }
    return g_fgIsVal;
}

static bool keyTapped(int vk) {
    static bool wasDown[256] = {false};
    bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    int idx = vk & 0xFF;
    bool tapped = down && !wasDown[idx];
    wasDown[idx] = down;
    return tapped;
}

static void sendLeftClick(void) {
    InterceptionMouseStroke s;
    std::memset(&s, 0, sizeof(s));
    s.state = INTERCEPTION_MOUSE_LEFT_BUTTON_DOWN;
    ic_send(g_ctx, g_mouse, reinterpret_cast<const InterceptionStroke*>(&s), 1);
    Sleep(25);
    std::memset(&s, 0, sizeof(s));
    s.state = INTERCEPTION_MOUSE_LEFT_BUTTON_UP;
    ic_send(g_ctx, g_mouse, reinterpret_cast<const InterceptionStroke*>(&s), 1);
    ++g_shots;
}

static void moveMouseRelative(int x, int y) {
    INPUT input = {0};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_MOVE;
    input.mi.dx = x;
    input.mi.dy = y;
    SendInput(1, &input, sizeof(INPUT));
}

// ==================== Triggerbot (Red) ====================
static const int TRIG_RADIUS     = 5;
static const int TRIG_MIN_PIX    = 2;
static const int TRIG_REACT_MIN  = 15;
static const int TRIG_REACT_MAX  = 30;
static const int TRIG_SHOT_CD    = 80;
static const int TRIG_MAX_BURST  = 2;

static bool trigCenterPixel(int cx, int cy) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
            COLORREF c = GetPixel(g_screenDC, cx + dx, cy + dy);
            if (c == CLR_INVALID) continue;
            if (isRedPixel(GetRValue(c), GetGValue(c), GetBValue(c))) return true;
        }
    return false;
}

static int trigCountPixels(int cx, int cy) {
    int hits = 0;
    for (int y = cy - TRIG_RADIUS; y <= cy + TRIG_RADIUS; ++y)
        for (int x = cx - TRIG_RADIUS; x <= cx + TRIG_RADIUS; ++x) {
            COLORREF c = GetPixel(g_screenDC, x, y);
            if (c == CLR_INVALID) continue;
            if (isRedPixel(GetRValue(c), GetGValue(c), GetBValue(c))) ++hits;
        }
    return hits;
}

// ==================== Aimbot (Red) ====================
static const int AIM_RADIUS       = 150;
static const int AIM_MIN_PIX      = 5;
static const float AIM_SMOOTH     = 0.15f;
static const int  AIM_MAX_SPEED   = 10;
static const int  AIM_DEADZONE    = 6;
static const int  AIM_SHOT_CD     = 140;
static const int  AIM_BURST_COUNT = 2;
static const int  AIM_BURST_GAP   = 25;
static const int  CLICK_DELAY_MIN = 15;
static const int  CLICK_DELAY_MAX = 45;

static bool aimFindTarget(int cx, int cy, int& outX, int& outY) {
    if (!BitBlt(g_aimMemDC, 0, 0, AIM_SCAN_SIZE, AIM_SCAN_SIZE, g_screenDC,
                cx - AIM_RADIUS, cy - AIM_RADIUS, SRCCOPY))
        return false;
    GdiFlush();

    const unsigned char* p = (const unsigned char*)g_aimBits;
    long totalX = 0, totalY = 0;
    int count = 0;
    const int total = AIM_SCAN_SIZE * AIM_SCAN_SIZE;

    for (int i = 0; i < total; ++i, p += 4) {
        int r = p[2], g = p[1], b = p[0];
        if (isRedPixel(r, g, b)) {
            int px = (i % AIM_SCAN_SIZE) + (cx - AIM_RADIUS);
            int py = (i / AIM_SCAN_SIZE) + (cy - AIM_RADIUS);
            totalX += px;
            totalY += py;
            ++count;
        }
    }

    if (count < AIM_MIN_PIX) return false;
    outX = (int)(totalX / count);
    outY = (int)(totalY / count);
    return true;
}

// ==================== Main ====================
int main(void) {
    SetProcessDPIAware();
    timeBeginPeriod(1);

    g_rng = (uint32_t)GetTickCount64() ^ ((uint32_t)GetCurrentProcessId() << 16) ^ 0x9E3779B9u;
    if (g_rng == 0) g_rng = 0x1234567u;

    printf("=====================================================\n");
    printf("  Valorant External - Triggerbot (Red) + Aimbot (Red)\n");
    printf("=====================================================\n");

    if (!loadInterception()) { timeEndPeriod(1); return 1; }

    g_ctx = ic_create_context();
    if (!g_ctx) {
        printf("ERROR: interception_create_context() failed.\n");
        printf("  Run as admin: install-interception.exe /install, then reboot.\n");
        timeEndPeriod(1);
        return 1;
    }

    for (int i = 0; i < INTERCEPTION_MAX_MOUSE; ++i) {
        InterceptionDevice dev = INTERCEPTION_MOUSE(i);
        wchar_t hwid[512];
        std::memset(hwid, 0, sizeof(hwid));
        unsigned int n = ic_get_hardware_id(g_ctx, dev, hwid,
                                            (unsigned int)(sizeof(hwid) - 2));
        if (n > 0) { g_mouse = dev; break; }
    }
    if (g_mouse == 0) {
        printf("ERROR: no mouse found through Interception.\n");
        ic_destroy_context(g_ctx);
        timeEndPeriod(1);
        return 1;
    }

    g_screenDC = GetDC(nullptr);

    g_aimMemDC = CreateCompatibleDC(g_screenDC);
    BITMAPINFO bmi;
    std::memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = AIM_SCAN_SIZE;
    bmi.bmiHeader.biHeight = -AIM_SCAN_SIZE;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    g_aimDib = CreateDIBSection(g_screenDC, &bmi, DIB_RGB_COLORS, &g_aimBits, nullptr, 0);
    if (!g_aimMemDC || !g_aimDib || !g_aimBits) {
        printf("ERROR: GDI init failed.\n");
        timeEndPeriod(1);
        return 1;
    }
    g_aimOldBmp = SelectObject(g_aimMemDC, g_aimDib);

    int cx, cy;
    crosshairCenter(cx, cy);
    printf("Screen       : %d x %d  (center %d,%d)\n",
           GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), cx, cy);
    printf("Color        : RED (255,0,0) for both\n");
    printf("Triggerbot   : F8  |  11x11 scan  |  max 2 shots per target\n");
    printf("Aimbot       : F9  |  301x301 scan  |  smooth aim  |  2-shot burst\n");
    printf("Quit         : F10\n");
    printf("Status       : OFF\n\n");
    SetConsoleTitleA("Valorant External [Trigger+Aimbot Red] - OFF");

    bool trigActive = false;
    bool aimActive  = false;
    bool trigArmed  = false;
    ULONGLONG trigReadyAt = 0;
    ULONGLONG trigNextShot = 0;
    ULONGLONG aimNextShot = 0;
    int trigBurst = 0;

    for (;;) {
        if (keyTapped(KEY_QUIT)) break;

        if (keyTapped(KEY_TRIG_TOGGLE)) {
            trigActive = !trigActive;
            trigArmed = false;
            trigBurst = 0;
            printf("Triggerbot: %s\n", trigActive ? "ON" : "OFF");
        }

        if (keyTapped(KEY_AIM_TOGGLE)) {
            aimActive = !aimActive;
            printf("Aimbot: %s\n", aimActive ? "ON" : "OFF");
        }

        SetConsoleTitleA((trigActive || aimActive)
            ? "Valorant External [Trigger+Aimbot Red] - ON"
            : "Valorant External [Trigger+Aimbot Red] - OFF");

        if (!isValorantForeground()) { Sleep(1); continue; }

        ULONGLONG now = GetTickCount64();
        if ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) { Sleep(1); continue; }

        int tx, ty;
        crosshairCenter(tx, ty);

        // ---------- Triggerbot ----------
        if (trigActive && now >= trigNextShot) {
            int hits = trigCountPixels(tx, ty);
            if (hits >= TRIG_MIN_PIX && trigCenterPixel(tx, ty)) {
                if (!trigArmed) {
                    trigArmed = true;
                    trigReadyAt = now + (ULONGLONG)randRange(TRIG_REACT_MIN, TRIG_REACT_MAX);
                }
                if (now >= trigReadyAt && trigBurst < TRIG_MAX_BURST) {
                    sendLeftClick();
                    trigNextShot = GetTickCount64() + TRIG_SHOT_CD;
                    ++trigBurst;
                    if (trigBurst >= TRIG_MAX_BURST) {
                        trigArmed = false;
                        trigBurst = 0;
                    }
                }
            } else {
                trigArmed = false;
                trigBurst = 0;
                trigReadyAt = 0;
            }
        }

        // ---------- Aimbot ----------
        if (aimActive && now >= aimNextShot) {
            int targetX, targetY;
            if (aimFindTarget(tx, ty, targetX, targetY)) {
                int dx = targetX - tx;
                int dy = targetY - ty;
                int dist = (int)std::sqrt((double)(dx * dx + dy * dy));

                if (dist <= AIM_DEADZONE) {
                    for (int i = 0; i < AIM_BURST_COUNT; ++i) {
                        Sleep(randRange(CLICK_DELAY_MIN, CLICK_DELAY_MAX));
                        sendLeftClick();
                        if (i < AIM_BURST_COUNT - 1) Sleep(AIM_BURST_GAP);
                    }
                    aimNextShot = GetTickCount64() + AIM_SHOT_CD;
                } else {
                    int moveX = (int)(dx * AIM_SMOOTH);
                    int moveY = (int)(dy * AIM_SMOOTH);
                    int moveDist = (int)std::sqrt((double)(moveX * moveX + moveY * moveY));
                    if (moveDist > AIM_MAX_SPEED) {
                        float scale = (float)AIM_MAX_SPEED / moveDist;
                        moveX = (int)(moveX * scale);
                        moveY = (int)(moveY * scale);
                    }
                    moveX += randRange(-1, 1);
                    moveY += randRange(-1, 1);
                    moveMouseRelative(moveX, moveY);
                }
            }
        }

        Sleep(1);
    }

    if (g_aimMemDC) { SelectObject(g_aimMemDC, g_aimOldBmp); DeleteDC(g_aimMemDC); }
    if (g_aimDib) DeleteObject(g_aimDib);
    if (g_screenDC) ReleaseDC(nullptr, g_screenDC);
    if (g_ctx) ic_destroy_context(g_ctx);
    timeEndPeriod(1);
    printf("Exit. Shots fired: %d\n", g_shots);
    return 0;
}