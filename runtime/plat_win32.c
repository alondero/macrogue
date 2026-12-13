/* Win32 host platform: window, framebuffer presentation, input, timing. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include "runtime.h"

bool plat_headless;
static HWND hwnd;
static int scale = 2;
static uint32_t *dib;
static BITMAPINFO bmi;
static LARGE_INTEGER freq, t0;
static double virtual_ms;
static uint32_t last_present_tick = 0xFFFFFFFF;
static DWORD last_present_ms;
static Point mouse;
static int button;
static uint8_t keymap[16];
static int quit_requested;
static char data_dir[MAX_PATH];

#define QSIZE 256
static HostEvent queue[QSIZE];
static int qhead, qtail;

static double now_ms(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart + virtual_ms;
}

uint32_t plat_ticks(void) { return (uint32_t)(now_ms() * 60.0 / 1000.0); }

void plat_sleep_ms(int ms) {
    if (ms <= 0) return;
    if (plat_headless) virtual_ms += ms;
    else Sleep((DWORD)ms);
}

static void push_event(int what, uint32_t msg, uint16_t mods) {
    int n = (qtail + 1) % QSIZE;
    if (n == qhead) return;
    HostEvent *e = &queue[qtail];
    e->what = what;
    e->message = msg;
    e->where = mouse;
    e->modifiers = mods;
    qtail = n;
}

int plat_next_event(HostEvent *ev, int remove) {
    if (qhead == qtail) return 0;
    *ev = queue[qhead];
    if (remove) qhead = (qhead + 1) % QSIZE;
    return 1;
}

void plat_flush_events(void) { qhead = qtail; }
Point plat_mouse(void) { return mouse; }
int plat_button(void) { return button; }
void plat_keymap(uint8_t out[16]) { memcpy(out, keymap, 16); }
int plat_quit_requested(void) { return quit_requested; }
const char *plat_data_dir(void) { return data_dir; }

void plat_set_data_dir(const char *dir) {
    if (!GetFullPathNameA(dir, MAX_PATH, data_dir, NULL)) snprintf(data_dir, sizeof data_dir, "%s", dir);
    size_t n = strlen(data_dir);
    while (n > 3 && (data_dir[n - 1] == '\\' || data_dir[n - 1] == '/')) data_dir[--n] = 0;
}

static int mac_keycode(int vk) {
    static const struct { int vk, mac; } map[] = {
        {'A', 0x00}, {'S', 0x01}, {'D', 0x02}, {'F', 0x03}, {'H', 0x04}, {'G', 0x05}, {'Z', 0x06},
        {'X', 0x07}, {'C', 0x08}, {'V', 0x09}, {'B', 0x0B}, {'Q', 0x0C}, {'W', 0x0D}, {'E', 0x0E},
        {'R', 0x0F}, {'Y', 0x10}, {'T', 0x11}, {'1', 0x12}, {'2', 0x13}, {'3', 0x14}, {'4', 0x15},
        {'6', 0x16}, {'5', 0x17}, {VK_OEM_PLUS, 0x18}, {'9', 0x19}, {'7', 0x1A}, {VK_OEM_MINUS, 0x1B},
        {'8', 0x1C}, {'0', 0x1D}, {VK_OEM_6, 0x1E}, {'O', 0x1F}, {'U', 0x20}, {VK_OEM_4, 0x21},
        {'I', 0x22}, {'P', 0x23}, {VK_RETURN, 0x24}, {'L', 0x25}, {'J', 0x26}, {VK_OEM_7, 0x27},
        {'K', 0x28}, {VK_OEM_1, 0x29}, {VK_OEM_5, 0x2A}, {VK_OEM_COMMA, 0x2B}, {VK_OEM_2, 0x2C},
        {'N', 0x2D}, {'M', 0x2E}, {VK_OEM_PERIOD, 0x2F}, {VK_TAB, 0x30}, {VK_SPACE, 0x31},
        {VK_OEM_3, 0x32}, {VK_BACK, 0x33}, {VK_ESCAPE, 0x35}, {VK_SHIFT, 0x38}, {VK_CAPITAL, 0x39},
        {VK_MENU, 0x3A}, {VK_CONTROL, 0x37}, {VK_DECIMAL, 0x41}, {VK_MULTIPLY, 0x43}, {VK_ADD, 0x45},
        {VK_CLEAR, 0x47}, {VK_DIVIDE, 0x4B}, {VK_SUBTRACT, 0x4E}, {VK_NUMPAD0, 0x52},
        {VK_NUMPAD1, 0x53}, {VK_NUMPAD2, 0x54}, {VK_NUMPAD3, 0x55}, {VK_NUMPAD4, 0x56},
        {VK_NUMPAD5, 0x57}, {VK_NUMPAD6, 0x58}, {VK_NUMPAD7, 0x59}, {VK_NUMPAD8, 0x5B},
        {VK_NUMPAD9, 0x5C}, {VK_HOME, 0x73}, {VK_PRIOR, 0x74}, {VK_DELETE, 0x75}, {VK_END, 0x77},
        {VK_NEXT, 0x79}, {VK_LEFT, 0x7B}, {VK_RIGHT, 0x7C}, {VK_DOWN, 0x7D}, {VK_UP, 0x7E},
        {VK_F1, 0x7A}, {VK_F2, 0x78}, {VK_F3, 0x63}, {VK_F4, 0x76},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (map[i].vk == vk) return map[i].mac;
    return -1;
}

static int special_char(int vk) {
    switch (vk) {
    case VK_LEFT: return 0x1C;
    case VK_RIGHT: return 0x1D;
    case VK_UP: return 0x1E;
    case VK_DOWN: return 0x1F;
    case VK_HOME: return 0x01;
    case VK_END: return 0x04;
    case VK_PRIOR: return 0x0B;
    case VK_NEXT: return 0x0C;
    case VK_DELETE: return 0x7F;
    case VK_ESCAPE: return 0x1B;
    case VK_CLEAR: return 0x1B;
    default: return -1;
    }
}

uint16_t plat_modifiers(void) {
    uint16_t m = 0;
    if (button) m |= 0; else m |= modBtnState;
    if (!plat_headless) {
        if (GetKeyState(VK_CONTROL) & 0x8000) m |= modCmdKey;
        if (GetKeyState(VK_SHIFT) & 0x8000) m |= modShiftKey;
        if (GetKeyState(VK_MENU) & 0x8000) m |= modOptionKey;
        if (GetKeyState(VK_CAPITAL) & 1) m |= modAlphaLock;
    }
    return m;
}

static void set_key(int mac, int down) {
    if (mac < 0 || mac > 127) return;
    /* KeyMap bit order: byte k/8, bit k%8 (little-endian bits within each byte) */
    if (down) keymap[mac >> 3] |= (uint8_t)(1 << (mac & 7));
    else keymap[mac >> 3] &= (uint8_t)~(1 << (mac & 7));
}

static int pending_vk_code = -1;

static LRESULT CALLBACK wndproc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CLOSE:
        quit_requested = 1;
        plat_shutdown();
        ExitProcess(0);
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        last_present_tick = 0xFFFFFFFF;
        plat_present();
        return 0;
    }
    case WM_MOUSEMOVE:
        mouse.h = (int16_t)(((short)LOWORD(lp)) / scale);
        mouse.v = (int16_t)(((short)HIWORD(lp)) / scale);
        return 0;
    case WM_LBUTTONDOWN:
        mouse.h = (int16_t)(((short)LOWORD(lp)) / scale);
        mouse.v = (int16_t)(((short)HIWORD(lp)) / scale);
        button = 1;
        SetCapture(h);
        push_event(evMouseDown, 0, plat_modifiers() & ~modBtnState);
        return 0;
    case WM_LBUTTONUP:
        mouse.h = (int16_t)(((short)LOWORD(lp)) / scale);
        mouse.v = (int16_t)(((short)HIWORD(lp)) / scale);
        button = 0;
        ReleaseCapture();
        push_event(evMouseUp, 0, plat_modifiers());
        return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN: {
        int vk = (int)wp;
        int mk = mac_keycode(vk);
        set_key(mk, 1);
        int repeat = (lp & (1 << 30)) != 0;
        uint16_t mods = plat_modifiers();
        int sc = special_char(vk);
        if (sc >= 0) {
            push_event(repeat ? evAutoKey : evKeyDown, (uint32_t)((mk & 0xFF) << 8) | (uint32_t)sc, mods);
            return 0;
        }
        if ((mods & modCmdKey) && ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9') || vk == VK_OEM_PERIOD)) {
            int ch = vk == VK_OEM_PERIOD ? '.' : (vk >= 'A' && vk <= 'Z' ? vk + 32 : vk);
            push_event(repeat ? evAutoKey : evKeyDown, (uint32_t)((mk & 0xFF) << 8) | (uint32_t)ch, mods);
            return 0;
        }
        pending_vk_code = mk;
        if (msg == WM_SYSKEYDOWN && vk == VK_F4) break;
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP: {
        int mk = mac_keycode((int)wp);
        set_key(mk, 0);
        push_event(evKeyUp, (uint32_t)((mk & 0xFF) << 8), plat_modifiers());
        return 0;
    }
    case WM_CHAR:
    case WM_SYSCHAR: {
        int ch = (int)wp;
        uint16_t mods = plat_modifiers();
        if ((mods & modCmdKey) && ch < 0x20 && ch != 0x0D && ch != 0x08 && ch != 0x09 && ch != 0x1B) return 0;
        if (ch == 0x0D && pending_vk_code < 0) pending_vk_code = 0x24;
        if (ch > 255) ch = '?';
        int repeat = (lp & (1 << 30)) != 0;
        push_event(repeat ? evAutoKey : evKeyDown, (uint32_t)(((pending_vk_code < 0 ? 0 : pending_vk_code) & 0xFF) << 8) | (uint32_t)ch, mods);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) { SetCursor(LoadCursor(NULL, IDC_ARROW)); return TRUE; }
        break;
    }
    return DefWindowProcA(h, msg, wp, lp);
}

void plat_init(bool headless, int sc) {
    plat_headless = headless;
    scale = sc < 1 ? 1 : sc;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    if (!data_dir[0]) {
        GetModuleFileNameA(NULL, data_dir, MAX_PATH);
        char *slash = strrchr(data_dir, '\\');
        if (slash) *slash = 0;
        strncat(data_dir, "\\MacRogueData", MAX_PATH - strlen(data_dir) - 1);
    }
    CreateDirectoryA(data_dir, NULL);
    mouse.h = SCREEN_W / 2;
    mouse.v = SCREEN_H / 2;
    if (headless) return;
    SetProcessDPIAware();
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = wndproc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "MacRogueWindow";
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(wc.hInstance, MAKEINTRESOURCE(1));
    RegisterClassA(&wc);
    RECT r = {0, 0, SCREEN_W * scale, SCREEN_H * scale};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    AdjustWindowRect(&r, style, FALSE);
    hwnd = CreateWindowA("MacRogueWindow", "Mac Rogue", style, CW_USEDEFAULT, CW_USEDEFAULT,
                         r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
    dib = (uint32_t *)malloc(SCREEN_W * SCREEN_H * 4);
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = SCREEN_W;
    bmi.bmiHeader.biHeight = -SCREEN_H;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    ShowWindow(hwnd, SW_SHOW);
}

void plat_shutdown(void) {
    if (hwnd) {
        HWND h = hwnd;
        hwnd = NULL;
        DestroyWindow(h);
    }
}

void plat_set_title(const char *s) {
    if (hwnd) SetWindowTextA(hwnd, s);
}

void plat_present(void) {
    if (!hwnd) return;
    const uint8_t *src = mem + LAYOUT_SCREEN_BASE;
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++, src += 4)
        dib[i] = ((uint32_t)src[1] << 16) | ((uint32_t)src[2] << 8) | src[3];
    HDC dc = GetDC(hwnd);
    StretchDIBits(dc, 0, 0, SCREEN_W * scale, SCREEN_H * scale, 0, 0, SCREEN_W, SCREEN_H, dib, &bmi,
                  DIB_RGB_COLORS, SRCCOPY);
    ReleaseDC(hwnd, dc);
    last_present_ms = GetTickCount();
}

void plat_maybe_present(void) {
    if (!hwnd) return;
    if (GetTickCount() - last_present_ms >= 15) plat_present();
}

void plat_pump(int wait_ms) {
    if (plat_headless) {
        script_tick();
        if (qhead == qtail && wait_ms > 0) {
            virtual_ms += wait_ms;
            script_tick();
        }
        return;
    }
    plat_maybe_present();
    if (wait_ms > 0 && qhead == qtail) MsgWaitForMultipleObjects(0, NULL, FALSE, (DWORD)wait_ms, QS_ALLINPUT);
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) ExitProcess(0);
        TranslateMessage(&m);
        DispatchMessageA(&m);
    }
    script_tick();
}

void plat_beep(void) {
    if (!plat_headless) MessageBeep(MB_OK);
}

int plat_file_dialog(int save, const char *prompt, const char *defname, char *out, int outlen) {
    if (plat_headless) {
        snprintf(out, outlen, "%s\\%s", data_dir, defname && *defname ? defname : "Rogue.save");
        return 1;
    }
    OPENFILENAMEA ofn = {0};
    char buf[MAX_PATH];
    snprintf(buf, sizeof buf, "%s", defname ? defname : "");
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = hwnd;
    ofn.lpstrFilter = "All files\0*.*\0";
    ofn.lpstrFile = buf;
    ofn.nMaxFile = sizeof buf;
    ofn.lpstrInitialDir = data_dir;
    ofn.lpstrTitle = prompt && *prompt ? prompt : NULL;
    ofn.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    BOOL ok = save ? GetSaveFileNameA(&ofn) : GetOpenFileNameA(&ofn);
    if (!ok) return 0;
    snprintf(out, outlen, "%s", buf);
    return 1;
}

/* ---- headless input script ----------------------------------------------------------- */
static char **script_lines;
static int script_n, script_pos;
static double script_wait_until;
bool script_exit_when_done;

void script_load(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) rt_fatal("cannot open script %s", path);
    for (int i = 0; i < script_n; i++) free(script_lines[i]);
    script_n = script_pos = 0;
    script_wait_until = 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!line[0] || line[0] == '#') continue;
        script_lines = (char **)realloc(script_lines, sizeof(char *) * (script_n + 1));
        script_lines[script_n++] = _strdup(line);
    }
    fclose(f);
}

void plat_screenshot(const char *path);

void script_tick(void) {
    while (script_pos < script_n && now_ms() >= script_wait_until) {
        char *l = script_lines[script_pos++];
        char arg[256] = {0};
        int x, y;
        if (sscanf(l, "wait %d", &x) == 1) {
            script_wait_until = now_ms() + x * 1000.0 / 60.0;
        } else if (!strncmp(l, "type ", 5)) {
            for (const char *p = l + 5; *p; p++) {
                push_event(evKeyDown, (uint8_t)*p, modBtnState);
                push_event(evKeyUp, 0, modBtnState);
            }
        } else if (!strcmp(l, "key return")) {
            push_event(evKeyDown, (0x24 << 8) | 0x0D, modBtnState);
        } else if (!strcmp(l, "key escape")) {
            push_event(evKeyDown, (0x35 << 8) | 0x1B, modBtnState);
        } else if (sscanf(l, "cmd %255s", arg) == 1) {
            push_event(evKeyDown, (uint8_t)arg[0], modBtnState | modCmdKey);
        } else if (sscanf(l, "click %d %d", &x, &y) == 2) {
            mouse.h = (int16_t)x;
            mouse.v = (int16_t)y;
            button = 1;
            push_event(evMouseDown, 0, 0);
            button = 0;
            push_event(evMouseUp, 0, modBtnState);
        } else if (sscanf(l, "mousedown %d %d", &x, &y) == 2) {
            mouse.h = (int16_t)x;
            mouse.v = (int16_t)y;
            button = 1;
            push_event(evMouseDown, 0, 0);
        } else if (sscanf(l, "mousemove %d %d", &x, &y) == 2) {
            mouse.h = (int16_t)x;
            mouse.v = (int16_t)y;
        } else if (!strcmp(l, "mouseup")) {
            button = 0;
            push_event(evMouseUp, 0, modBtnState);
        } else if (sscanf(l, "screenshot %255s", arg) == 1) {
            plat_screenshot(arg);
        } else if (!strcmp(l, "quit")) {
            rt_log("script: quit");
            plat_shutdown();
            exit(0);
        } else {
            rt_fatal("bad script line: %s", l);
        }
    }
    if (script_exit_when_done && script_lines && script_pos >= script_n && now_ms() >= script_wait_until) {
        rt_log("script: finished");
        exit(0);
    }
}

void plat_screenshot(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int w = SCREEN_W, h = SCREEN_H, row = w * 3, pad = (4 - row % 4) % 4;
    uint32_t size = 54 + (row + pad) * h;
    uint8_t hdr[54] = {'B', 'M'};
    memcpy(hdr + 2, &size, 4);
    hdr[10] = 54;
    hdr[14] = 40;
    memcpy(hdr + 18, &w, 4);
    memcpy(hdr + 22, &h, 4);
    hdr[26] = 1;
    hdr[28] = 24;
    fwrite(hdr, 1, 54, f);
    for (int yy = h - 1; yy >= 0; yy--) {
        const uint8_t *src = mem + LAYOUT_SCREEN_BASE + yy * w * 4;
        for (int xx = 0; xx < w; xx++, src += 4) {
            uint8_t px[3] = {src[3], src[2], src[1]};
            fwrite(px, 1, 3, f);
        }
        static const uint8_t z[4] = {0};
        fwrite(z, 1, pad, f);
    }
    fclose(f);
    rt_log("script: screenshot %s", path);
}

/* Clipboard text: Mac line ends (CR) <-> Windows CRLF; bytes are passed through. */
void plat_clipboard_set(const char *mac_text, int n) {
    if (plat_headless || !OpenClipboard(NULL)) return;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (SIZE_T)n * 2 + 1);
    if (g) {
        char *p = (char *)GlobalLock(g);
        int o = 0;
        for (int i = 0; i < n; i++) {
            if (mac_text[i] == '\r') p[o++] = '\r', p[o++] = '\n';
            else p[o++] = mac_text[i];
        }
        p[o] = 0;
        GlobalUnlock(g);
        SetClipboardData(CF_TEXT, g);
    }
    CloseClipboard();
}

int plat_clipboard_get(char **mac_text) {
    *mac_text = NULL;
    if (plat_headless || !OpenClipboard(NULL)) return 0;
    int n = 0;
    HANDLE g = GetClipboardData(CF_TEXT);
    if (g) {
        const char *p = (const char *)GlobalLock(g);
        if (p) {
            size_t len = strlen(p);
            *mac_text = (char *)malloc(len + 1);
            for (size_t i = 0; i < len; i++)
                if (p[i] != '\n') (*mac_text)[n++] = p[i] == '\r' ? '\r' : p[i];
            GlobalUnlock(g);
        }
    }
    CloseClipboard();
    return n;
}
