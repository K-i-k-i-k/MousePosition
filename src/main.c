/*
 * Mouse Position - live mouse position tray app for Windows (multi-monitor aware)
 *
 * Licensed under Creative Commons Attribution 4.0 International (CC BY 4.0)
 * https://creativecommons.org/licenses/by/4.0/  - see the LICENSE file.
 */
#define WINVER 0x0601
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <shellapi.h>
#include <stdio.h>
#include <wchar.h>

#define IDI_APP        1
#define WM_TRAY        (WM_APP + 1)
#define WM_SHOWME      (WM_APP + 2)
#define IDC_STARTUP    100
#define IDC_REFRESH    101
#define IDM_SHOW       201
#define IDM_EXIT       202
#define TIMER_ID       1

#define CLIENT_W 340
#define CLIENT_H 215

#define COL_BG    RGB(0x18, 0x18, 0x1c)
#define COL_TEXT  RGB(0xd2, 0xd2, 0xdc)
#define COL_LABEL RGB(0x96, 0x96, 0xa0)
#define COL_X     RGB(0x50, 0xdc, 0x8c)
#define COL_Y     RGB(0x5a, 0xaa, 0xff)
#define COL_DIM   RGB(0x6a, 0x6a, 0x74)

static const WCHAR *RUN_KEY  = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const WCHAR *APP_KEY  = L"Software\\MousePosition";
static const WCHAR *RUN_NAME = L"MousePosition";

static HINSTANCE g_inst;
static HWND g_wnd, g_chkStartup, g_chkRefresh;
static HBRUSH g_bgBrush;
static HFONT g_fontBig, g_fontSmall;
static NOTIFYICONDATAW g_nid;
static UINT g_taskbarCreated;
static POINT g_last = { -99999, -99999 };
static BOOL g_hidden = FALSE;
static BOOL g_mini = FALSE;          /* compact always-on-top readout while "minimized" + locked */
static HFONT g_fontMini;
#define WND_STYLE (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN)
#define MINI_W 300
#define MINI_H 46
static BOOL g_lockMonitor = FALSE;   /* "Refresh this monitor" */
static BOOL g_cursorOnMon = TRUE;
static POINT g_shown = { 0, 0 };     /* last position accepted for display */

/* ---------------- monitor helpers ---------------- */
typedef struct { HMONITOR primary, second; int count; } MonInfo;

static BOOL CALLBACK enumProc(HMONITOR hm, HDC dc, LPRECT r, LPARAM lp)
{
    MonInfo *mi = (MonInfo *)lp;
    MONITORINFO info = { sizeof(info) };
    GetMonitorInfoW(hm, &info);
    mi->count++;
    if (info.dwFlags & MONITORINFOF_PRIMARY) mi->primary = hm;
    else if (!mi->second) mi->second = hm;
    return TRUE;
}

/* "2nd monitor" = first non-primary monitor, or the primary if only one */
static HMONITOR getTargetMonitor(void)
{
    MonInfo mi = { 0 };
    EnumDisplayMonitors(NULL, NULL, enumProc, (LPARAM)&mi);
    if (mi.second) return mi.second;
    if (mi.primary) return mi.primary;
    return MonitorFromPoint((POINT){0,0}, MONITOR_DEFAULTTOPRIMARY);
}

static BOOL getMonRect(HMONITOR hm, RECT *work, RECT *full)
{
    MONITORINFO info = { sizeof(info) };
    if (!GetMonitorInfoW(hm, &info)) return FALSE;
    if (work) *work = info.rcWork;
    if (full) *full = info.rcMonitor;
    return TRUE;
}

static void centerOnMonitor(HWND h)
{
    RECT wr, mr, r;
    GetWindowRect(h, &r);
    int w = r.right - r.left, ht = r.bottom - r.top;
    if (!getMonRect(getTargetMonitor(), &wr, &mr)) return;
    int x = wr.left + ((wr.right - wr.left) - w) / 2;
    int y = wr.top + ((wr.bottom - wr.top) - ht) / 2;
    SetWindowPos(h, HWND_TOPMOST, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
}

/* keep the window fully inside the target monitor (used when locked) */
static void clampToMonitor(RECT *r)
{
    RECT wr;
    if (!getMonRect(getTargetMonitor(), &wr, NULL)) return;
    int w = r->right - r->left, h = r->bottom - r->top;
    if (r->left < wr.left) r->left = wr.left;
    if (r->top < wr.top) r->top = wr.top;
    if (r->left + w > wr.right) r->left = wr.right - w;
    if (r->top + h > wr.bottom) r->top = wr.bottom - h;
    r->right = r->left + w;
    r->bottom = r->top + h;
}

/* tracking area = every monitor except the 1st (primary): 2nd, 3rd, 4th ...
   with a single monitor there is nothing to exclude, so everything counts */
static BOOL pointOnTarget(POINT p)
{
    MonInfo mi = { 0 };
    EnumDisplayMonitors(NULL, NULL, enumProc, (LPARAM)&mi);
    if (mi.count <= 1) return TRUE;
    HMONITOR hm = MonitorFromPoint(p, MONITOR_DEFAULTTONULL);
    return hm && hm != mi.primary;
}

/* ---------------- settings ---------------- */
static BOOL startupEnabled(void)
{
    WCHAR buf[520]; DWORD sz = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, RUN_KEY, RUN_NAME, RRF_RT_REG_SZ, NULL, buf, &sz) == ERROR_SUCCESS;
}

static void setStartup(BOOL on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        WCHAR path[MAX_PATH], cmd[MAX_PATH + 16];
        GetModuleFileNameW(NULL, path, MAX_PATH);
        swprintf(cmd, MAX_PATH + 16, L"\"%ls\" --tray", path);
        RegSetValueExW(k, RUN_NAME, 0, REG_SZ, (BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(WCHAR)));
    } else {
        RegDeleteValueW(k, RUN_NAME);
    }
    RegCloseKey(k);
}

static BOOL loadLockSetting(void)
{
    DWORD v = 0, sz = sizeof(v);
    RegGetValueW(HKEY_CURRENT_USER, APP_KEY, L"RefreshThisMonitor", RRF_RT_REG_DWORD, NULL, &v, &sz);
    return v != 0;
}

static void saveLockSetting(BOOL on)
{
    HKEY k; DWORD v = on ? 1 : 0;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, APP_KEY, 0, NULL, 0, KEY_SET_VALUE, NULL, &k, NULL) == ERROR_SUCCESS) {
        RegSetValueExW(k, L"RefreshThisMonitor", 0, REG_DWORD, (BYTE *)&v, sizeof(v));
        RegCloseKey(k);
    }
}

/* ---------------- tray ---------------- */
static void trayAdd(void)
{
    ZeroMemory(&g_nid, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_wnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(g_inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                    GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wcscpy(g_nid.szTip, L"Mouse Position v2.4 (click to open)");
    Shell_NotifyIconW(NIM_ADD, &g_nid);
}

static void trayRemove(void) { Shell_NotifyIconW(NIM_DELETE, &g_nid); }

/* ---------------- tracking ---------------- */
static UINT timerInterval(void)
{
    return g_hidden ? 20 : 10;
    /* visible: smooth. hidden but locked: keep working in background, lighter. */
    return g_hidden ? 50 : 10;
}

static void exitMini(void);
static void startTimer(void) { SetTimer(g_wnd, TIMER_ID, timerInterval(), NULL); }

/* "hidden" = invisible, click-through 1px window kept alive on the 2nd monitor, so the app never really stops */
static BOOL g_ghost = FALSE;
static RECT g_savedRect;

static void ghostOn(void)
{
    RECT wr = { 0, 0, 0, 0 };
    if (g_ghost) return;
    g_ghost = TRUE;
    GetWindowRect(g_wnd, &g_savedRect);
    ShowWindow(g_wnd, SW_HIDE);
    LONG_PTR ex = GetWindowLongPtrW(g_wnd, GWL_EXSTYLE);
    ex |= WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;
    SetWindowLongPtrW(g_wnd, GWL_EXSTYLE, ex);
    SetLayeredWindowAttributes(g_wnd, 0, 1, LWA_ALPHA);
    SetWindowRgn(g_wnd, CreateRectRgn(0, 0, 1, 1), FALSE);
    getMonRect(getTargetMonitor(), &wr, NULL);
    SetWindowPos(g_wnd, HWND_TOPMOST, wr.left, wr.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

static void ghostOff(void)
{
    if (!g_ghost) return;
    g_ghost = FALSE;
    ShowWindow(g_wnd, SW_HIDE);
    LONG_PTR ex = GetWindowLongPtrW(g_wnd, GWL_EXSTYLE);
    ex &= ~(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW);
    SetWindowLongPtrW(g_wnd, GWL_EXSTYLE, ex);
    SetWindowRgn(g_wnd, NULL, FALSE);
    SetWindowPos(g_wnd, HWND_TOPMOST, g_savedRect.left, g_savedRect.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
}

static void showMain(void)
{
    g_hidden = FALSE;
    ghostOff();
    if (IsIconic(g_wnd)) ShowWindow(g_wnd, SW_RESTORE);
    exitMini();
    if (g_lockMonitor) {
        RECT r; GetWindowRect(g_wnd, &r);
        clampToMonitor(&r);
        SetWindowPos(g_wnd, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE);
    }
    ShowWindow(g_wnd, SW_SHOW);
    ShowWindow(g_wnd, SW_RESTORE);
    SetForegroundWindow(g_wnd);
    startTimer();
    InvalidateRect(g_wnd, NULL, FALSE);
}

/* locked mode: "minimize" turns the app into a small always-on-top X/Y readout on the 2nd monitor */
static void enterMini(void)
{
    RECT wr, r = { 0, 0, MINI_W, MINI_H };
    g_hidden = FALSE;
    g_mini = TRUE;
    ShowWindow(g_chkStartup, SW_HIDE);
    ShowWindow(g_chkRefresh, SW_HIDE);
    AdjustWindowRectEx(&r, WND_STYLE, FALSE, WS_EX_TOPMOST);
    int w = r.right - r.left, h = r.bottom - r.top;
    if (!getMonRect(getTargetMonitor(), &wr, NULL)) return;
    SetWindowPos(g_wnd, HWND_TOPMOST, wr.right - w - 16, wr.top + 16, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    if (IsIconic(g_wnd)) ShowWindow(g_wnd, SW_SHOWNOACTIVATE);
    startTimer();
    InvalidateRect(g_wnd, NULL, FALSE);
}

static void exitMini(void)
{
    RECT r = { 0, 0, CLIENT_W, CLIENT_H };
    if (!g_mini) return;
    g_mini = FALSE;
    AdjustWindowRectEx(&r, WND_STYLE, FALSE, WS_EX_TOPMOST);
    SetWindowPos(g_wnd, HWND_TOPMOST, 0, 0, r.right - r.left, r.bottom - r.top, SWP_NOMOVE | SWP_NOACTIVATE);
    ShowWindow(g_chkStartup, SW_SHOW);
    ShowWindow(g_chkRefresh, SW_SHOW);
    centerOnMonitor(g_wnd);
    InvalidateRect(g_wnd, NULL, TRUE);
}

static void hideToTray(void)
{
    g_hidden = TRUE;
    ghostOn();      /* keep the app alive and tracking on the 2nd monitor while hidden */
    startTimer();
}

static void pollCursor(void)
{
    POINT p;
    if (!GetCursorPos(&p)) return;
    BOOL on = TRUE;
    if (g_lockMonitor) on = pointOnTarget(p);   /* only works on the 2nd monitor */
    if (on) {
        if (p.x != g_shown.x || p.y != g_shown.y || !g_cursorOnMon) {
            g_shown = p;
            g_cursorOnMon = TRUE;
            if (!g_hidden) InvalidateRect(g_wnd, NULL, FALSE);
        }
    } else if (g_cursorOnMon) {
        g_cursorOnMon = FALSE;
        if (!g_hidden) InvalidateRect(g_wnd, NULL, FALSE);
    }
}

/* ---------------- painting ---------------- */
static void paint(HWND h)
{
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc; GetClientRect(h, &rc);
    HDC mem = CreateCompatibleDC(dc);
    HBITMAP bmp = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
    HGDIOBJ oldBmp = SelectObject(mem, bmp);
    FillRect(mem, &rc, g_bgBrush);
    SetBkMode(mem, TRANSPARENT);

    HGDIOBJ oldF = SelectObject(mem, g_fontSmall);
    if (g_mini) {
        WCHAR mb[96];
        SelectObject(mem, g_fontMini);
        if (g_cursorOnMon) {
            swprintf(mb, 96, L"X: %-5d", (int)g_shown.x);
            RECT ra = { 8, 0, rc.right / 2, rc.bottom };
            SetTextColor(mem, COL_X);
            DrawTextW(mem, mb, -1, &ra, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
            swprintf(mb, 96, L"Y: %-5d", (int)g_shown.y);
            RECT rb = { rc.right / 2, 0, rc.right - 8, rc.bottom };
            SetTextColor(mem, COL_Y);
            DrawTextW(mem, mb, -1, &rb, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        } else {
            SetTextColor(mem, COL_DIM);
            RECT rr = { 0, 0, rc.right, rc.bottom };
            DrawTextW(mem, L"cursor not on this monitor", -1, &rr, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        }
        goto paint_done;
    }
    SetTextColor(mem, COL_LABEL);
    RECT r1 = { 0, 12, rc.right, 36 };
    DrawTextW(mem, L"LIVE MOUSE POSITION (screen pixels)", -1, &r1, DT_CENTER | DT_SINGLELINE | DT_VCENTER);

    WCHAR buf[64];
    SelectObject(mem, g_fontBig);
    if (g_cursorOnMon) {
        SetTextColor(mem, COL_X);
        swprintf(buf, 64, L"X: %d", (int)g_shown.x);
        RECT r2 = { 0, 40, rc.right, 90 };
        DrawTextW(mem, buf, -1, &r2, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
        SetTextColor(mem, COL_Y);
        swprintf(buf, 64, L"Y: %d", (int)g_shown.y);
        RECT r3 = { 0, 90, rc.right, 140 };
        DrawTextW(mem, buf, -1, &r3, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
    } else {
        SelectObject(mem, g_fontSmall);
        SetTextColor(mem, COL_DIM);
        RECT r2 = { 10, 48, rc.right - 10, 132 };
        DrawTextW(mem, L"Cursor is on the 1st monitor.\nWorks on monitor 2, 3, 4 ... only.", -1, &r2,
                  DT_CENTER | DT_VCENTER | DT_WORDBREAK);
    }

paint_done:
    BitBlt(dc, 0, 0, rc.right, rc.bottom, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldF);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(h, &ps);
}

/* ---------------- window proc ---------------- */
static void showTrayMenu(HWND h)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_SHOW, L"Show");
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"Exit");
    SetMenuDefaultItem(m, IDM_SHOW, FALSE);
    POINT p; GetCursorPos(&p);
    SetForegroundWindow(h);
    TrackPopupMenu(m, TPM_RIGHTBUTTON, p.x, p.y, 0, h, NULL);
    PostMessageW(h, WM_NULL, 0, 0);
    DestroyMenu(m);
}

static LRESULT CALLBACK wndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_taskbarCreated && msg == g_taskbarCreated) { trayAdd(); return 0; }

    switch (msg) {
    case WM_CREATE: {
        g_wnd = h;
        g_bgBrush = CreateSolidBrush(COL_BG);
        g_fontBig = CreateFontW(-40, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                                FIXED_PITCH | FF_MODERN, L"Consolas");
        g_fontSmall = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                                  FIXED_PITCH | FF_MODERN, L"Consolas");
        g_fontMini = CreateFontW(-22, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY,
                                 FIXED_PITCH | FF_MODERN, L"Consolas");
        g_chkStartup = CreateWindowExW(0, L"BUTTON", L"Run at Windows startup",
                                       WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                       20, 148, 300, 24, h, (HMENU)(INT_PTR)IDC_STARTUP, g_inst, NULL);
        g_chkRefresh = CreateWindowExW(0, L"BUTTON", L"Refresh this monitor",
                                       WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                       20, 176, 300, 24, h, (HMENU)(INT_PTR)IDC_REFRESH, g_inst, NULL);
        SendMessageW(g_chkStartup, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
        SendMessageW(g_chkRefresh, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), TRUE);
        SendMessageW(g_chkStartup, BM_SETCHECK, startupEnabled() ? BST_CHECKED : BST_UNCHECKED, 0);
        g_lockMonitor = loadLockSetting();
        SendMessageW(g_chkRefresh, BM_SETCHECK, g_lockMonitor ? BST_CHECKED : BST_UNCHECKED, 0);
        trayAdd();
        SetTimer(h, TIMER_ID, 10, NULL);
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN: {
        HDC dc = (HDC)wp;
        SetTextColor(dc, COL_TEXT);
        SetBkColor(dc, COL_BG);
        return (LRESULT)g_bgBrush;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT:
        paint(h);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_ID) pollCursor();
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case IDC_STARTUP:
            setStartup(SendMessageW(g_chkStartup, BM_GETCHECK, 0, 0) == BST_CHECKED);
            return 0;
        case IDC_REFRESH:
            g_lockMonitor = (SendMessageW(g_chkRefresh, BM_GETCHECK, 0, 0) == BST_CHECKED);
            saveLockSetting(g_lockMonitor);
            if (g_lockMonitor) {
                RECT r; GetWindowRect(h, &r);
                clampToMonitor(&r);
                SetWindowPos(h, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE);
            }
            else SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            g_cursorOnMon = TRUE;
            pollCursor();
            InvalidateRect(h, NULL, FALSE);
            return 0;
        case IDM_SHOW: showMain(); return 0;
        case IDM_EXIT: DestroyWindow(h); return 0;
        }
        break;
    case WM_TRAY:
        if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) showMain();
        else if (lp == WM_RBUTTONUP) showTrayMenu(h);
        return 0;
    case WM_SHOWME:
        showMain();
        return 0;
    case WM_MOVING:
        if (g_lockMonitor) { clampToMonitor((RECT *)lp); return TRUE; }
        break;
    case WM_LBUTTONUP:
        if (g_mini) exitMini();
        return 0;
    case WM_SIZE:
        if (wp == SIZE_MINIMIZED) PostMessageW(h, WM_APP + 3, 0, 0); /* e.g. Win+D */
        break;
    case WM_APP + 3:
        hideToTray();
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) != WA_INACTIVE && g_lockMonitor)
            SetWindowPos(h, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        break;
    case WM_DISPLAYCHANGE:
        if (g_mini) { enterMini(); return 0; }
        if (g_lockMonitor) {
            RECT r; GetWindowRect(h, &r);
            clampToMonitor(&r);
            SetWindowPos(h, HWND_TOPMOST, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return 0;
    case WM_SYSCOMMAND:
        if ((wp & 0xFFF0) == SC_MINIMIZE) {
            hideToTray();
            return 0;
        }
        break;
    case WM_CLOSE:
        hideToTray();
        return 0;
    case WM_DESTROY:
        KillTimer(h, TIMER_ID);
        trayRemove();
        DeleteObject(g_bgBrush);
        DeleteObject(g_fontBig);
        DeleteObject(g_fontSmall);
        DeleteObject(g_fontMini);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, LPWSTR cmd, int show)
{
    g_inst = inst;
    {   /* close the old original app if it is still running in the tray */
        HWND old = FindWindowW(L"MousePosWnd", NULL);
        if (old) { PostMessageW(old, WM_COMMAND, 0xCA, 0); Sleep(300); }
        HWND prev2 = FindWindowW(L"MousePosWndV2", NULL);   /* an earlier v2 build */
        if (prev2) { PostMessageW(prev2, WM_COMMAND, IDM_EXIT, 0); Sleep(500); }
    }
    HANDLE mtx = CreateMutexW(NULL, TRUE, L"MousePosition_v2_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"MousePosWndV2", NULL);
        if (other) PostMessageW(other, WM_SHOWME, 0, 0);
        return 0;
    }
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
    wc.lpszClassName = L"MousePosWndV2";
    RegisterClassW(&wc);

    RECT r = { 0, 0, CLIENT_W, CLIENT_H };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRectEx(&r, style, FALSE, WS_EX_TOPMOST);
    HWND h = CreateWindowExW(WS_EX_TOPMOST, L"MousePosWndV2", L"Mouse Position v2.4", style,
                             CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                             NULL, NULL, inst, NULL);
    if (!h) return 1;

    /* always open first on the 2nd monitor (if any) */
    centerOnMonitor(h);

    if (wcsstr(cmd ? cmd : L"", L"--tray")) {
        g_hidden = TRUE;
        ghostOn();
        startTimer();
    } else {
        ShowWindow(h, SW_SHOW);
        centerOnMonitor(h);
        UpdateWindow(h);
    }

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    ReleaseMutex(mtx);
    return (int)m.wParam;
}
