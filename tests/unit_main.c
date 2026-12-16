/* Unit tests for the Toolbox runtime, linked against the full runtime and generated code. */
#include <windows.h>
#include "wm.h"

static int failures, checks;

#define CHECK(cond)                                                                 \
    do {                                                                            \
        checks++;                                                                   \
        if (!(cond)) {                                                              \
            failures++;                                                             \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                           \
    } while (0)

static void test_hr_copy_of_empty_region(void) {
    HRgn empty, dst;
    hr_init(&empty);
    hr_init(&dst);
    hr_from_rect(&dst, mkrect(0, 0, 10, 10));
    hr_copy(&dst, &empty);
    CHECK(hr_is_empty(&dst));
    hr_free(&dst);
}

static void test_hr_ops(void) {
    HRgn a, b, out;
    hr_init(&a);
    hr_init(&b);
    hr_init(&out);
    hr_from_rect(&a, mkrect(0, 0, 10, 10));
    hr_from_rect(&b, mkrect(5, 5, 15, 15));
    hr_op(&out, &a, &b, HR_SECT);
    Rect r = hr_bbox(&out);
    CHECK(r.top == 5 && r.left == 5 && r.bottom == 10 && r.right == 10);
    hr_op(&out, &a, &b, HR_DIFF);
    CHECK(hr_contains(&out, 1, 1));
    CHECK(!hr_contains(&out, 6, 6));
    hr_op(&out, &a, &b, HR_UNION);
    r = hr_bbox(&out);
    CHECK(r.top == 0 && r.left == 0 && r.bottom == 15 && r.right == 15);
    CHECK(!hr_contains(&out, 12, 2));
    hr_free(&a);
    hr_free(&b);
    hr_free(&out);
}

static void write_script(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    fputs(text, f);
    fclose(f);
}

static uint32_t get_new_dialog(int16_t id) {
    PUSH32(0);
    PUSH16((uint16_t)id);
    PUSH32(0);
    PUSH32(0xFFFFFFFFu);
    TRAP(0xA97C);
    return POP32();
}

static int16_t modal_dialog(void) {
    uint32_t item = sys_alloc(2);
    PUSH32(0);
    PUSH32(item);
    TRAP(0xA991);
    return (int16_t)RD16(item);
}

/* DLOG 132 sits at (84,42); its OK button (item 3) is at local (70,150)-(91,219). */
static void test_modal_dialog_click_hits_button(void) {
    write_script("build/unit_click.txt", "click 226 164\n");
    script_load("build/unit_click.txt");
    uint32_t d = get_new_dialog(132);
    CHECK(d != 0);
    CHECK(modal_dialog() == 3);
    PUSH32(d);
    TRAP(0xA983);
}

/* Code addresses into the string pool were relocated at compile time to LAYOUT_STRS_BASE. */
static void test_strs_pool_is_loaded(void) {
    uint32_t len;
    const uint8_t *strs = rsrc_raw(FOURCC('S', 'T', 'R', 'S'), 0, &len);
    CHECK(strs != NULL && len > 0);
    CHECK(strs && memcmp(mem + LAYOUT_STRS_BASE, strs, len) == 0);
}

static int count_dark_pixels(Rect r) {
    int n = 0;
    for (int y = r.top; y < r.bottom; y++)
        for (int x = r.left; x < r.right; x++)
            if (wm_screen_pixel(x, y) != 0xFFFFFF) n++;
    return n;
}

/* The game draws its messages with its own bitmap font, NFNT 128 ("Rogue Font"). */
static void test_nfnt_text_draws_pixels(void) {
    DrawCtx c;
    ctx_screen(&c, NULL);
    Rect area = mkrect(200, 200, 240, 400);
    ctx_solid_rect(&c, area, 0xFFFFFF);
    c.fg = 0x000000;
    const uint8_t s[] = "unknown command";
    ctx_draw_text(&c, 210, 225, s, 15, 128, 12, 0, 1);
    ctx_free(&c);
    CHECK(count_dark_pixels(area) > 40);
}

/* srcCopy text paints the whole character cell, so spaces erase what was there. */
static void test_srccopy_text_erases_cell_background(void) {
    DrawCtx c;
    ctx_screen(&c, NULL);
    Rect area = mkrect(300, 200, 330, 300);
    ctx_solid_rect(&c, area, 0xFFFFFF);
    c.fg = 0x000000;
    c.bk = 0xFFFFFF;
    const uint8_t eight[] = "88", spaces[] = "    ";
    ctx_draw_text(&c, 210, 320, eight, 2, 0, 12, 0, 0);
    CHECK(count_dark_pixels(area) > 10);
    ctx_draw_text(&c, 210, 320, spaces, 4, 0, 12, 0, 0);
    CHECK(count_dark_pixels(area) == 0);
    ctx_free(&c);
}

/* DLOG 134 sits at (48,6); item 16 is colour icon 30 at local (20,360)-(52,392). */
static void test_dialog_icon_item_is_drawn(void) {
    uint32_t d = get_new_dialog(134);
    CHECK(d != 0);
    dialog_draw(d);
    CHECK(count_dark_pixels(mkrect(68, 366, 100, 398)) > 150);
    PUSH32(d);
    TRAP(0xA983);
}


static DrawCtx surface_test_ctx(Surface s, Rect clip, uint32_t fg, uint32_t bk) {
    DrawCtx c;
    memset(&c, 0, sizeof c);
    c.s = s;
    c.fg = fg;
    c.bk = bk;
    hr_init(&c.clip);
    hr_from_rect(&c.clip, clip);
    return c;
}

static void test_copymask_1bit_uses_port_colors(void) {
    uint32_t bits = sys_alloc(16), pixels = sys_alloc(8 * 4);
    WR8(bits, 0x80);
    WR8(bits + 1, 0xFF);
    Surface src = {bits, 1, 1, mkrect(0, 0, 1, 8), 0};
    Surface mask = {bits + 1, 1, 1, mkrect(0, 0, 1, 8), 0};
    Surface dsts = {pixels, 8 * 4, 32, mkrect(0, 0, 1, 8), 0};
    DrawCtx c = surface_test_ctx(dsts, mkrect(0, 0, 1, 8), 0x112233, 0x445566);
    draw_mask_bits(&c, &src, &mask, mkrect(0, 0, 1, 8), mkrect(0, 0, 1, 8));
    CHECK(surf_get_rgb(&dsts, 0, 0) == 0x112233);
    CHECK(surf_get_rgb(&dsts, 1, 0) == 0x445566);
    ctx_free(&c);
}

static void test_copymask_fast_path_does_not_write_outside_destination(void) {
    uint32_t block = sys_alloc(1024);
    memset(mem + block, 0xAA, 1024);
    uint32_t base = block + 512;
    Surface dsts = {base, 4 * 4, 32, mkrect(0, 0, 4, 4), 0};
    uint32_t bits = sys_alloc(32);
    memset(mem + bits, 0x11, 8);
    memset(mem + bits + 8, 0xFF, 4);
    Surface src = {bits, 2, 4, mkrect(0, 0, 4, 4), 0};
    Surface mask = {bits + 8, 1, 1, mkrect(0, 0, 4, 4), 0};
    DrawCtx c = surface_test_ctx(dsts, mkrect(-10, -10, 10, 10), 0, 0);
    draw_mask_bits(&c, &src, &mask, mkrect(0, 0, 4, 4), mkrect(0, -2, 4, 2));
    int guard_changed = 0;
    for (uint32_t a = block; a < base; a++)
        if (mem[a] != 0xAA) guard_changed = 1;
    CHECK(!guard_changed);
    ctx_free(&c);
}

static void test_copymask_fast_path_respects_source_and_mask_widths(void) {
    uint32_t bits = sys_alloc(32), pixels = sys_alloc(4 * 4);
    memset(mem + bits, 0xFF, 16);
    memset(mem + pixels, 0xAA, 16);
    Surface src = {bits, 2, 4, mkrect(0, 0, 4, 1), 0};
    Surface mask = {bits + 8, 1, 1, mkrect(0, 0, 4, 1), 0};
    Surface dsts = {pixels, 4 * 4, 32, mkrect(0, 0, 4, 4), 0};
    DrawCtx c = surface_test_ctx(dsts, mkrect(0, 0, 4, 4), 0, 0);
    draw_mask_bits(&c, &src, &mask, mkrect(0, 0, 4, 4), mkrect(0, 0, 4, 4));
    CHECK(surf_get_rgb(&dsts, 1, 0) == 0xAAAAAA);
    CHECK(surf_get_rgb(&dsts, 2, 0) == 0xAAAAAA);
    CHECK(surf_get_rgb(&dsts, 3, 0) == 0xAAAAAA);
    ctx_free(&c);
}

/* ---- window manager: native windows -------------------------------------------------------- */
static uint32_t new_cwindow(Rect bounds, const char *title, int proc, int goaway) {
    uint32_t t = sys_alloc(256), r = sys_alloc(8);
    c_to_pstr(title, t);
    wr_rect(r, bounds);
    PUSH32(0);
    PUSH32(0);
    PUSH32(r);
    PUSH32(t);
    PUSH16(0x0100);
    PUSH16((uint16_t)proc);
    PUSH32(0xFFFFFFFFu);
    PUSH16(goaway ? 0x0100 : 0);
    PUSH32(0);
    TRAP(0xAA45);
    return POP32();
}

static void dispose_window(uint32_t w) {
    PUSH32(w);
    TRAP(0xA914);
}

static void paint_port_rect(uint32_t w) {
    PUSH32(w);
    TRAP(0xA873);
    PUSH32(w + PORT_RECT);
    TRAP(0xA8A2);
}

static int get_next_event_mask(uint32_t ev, uint16_t mask) {
    PUSH16(0);
    PUSH16(mask);
    PUSH32(ev);
    TRAP(0xA970);
    return (POP16() >> 8) != 0;
}

static int get_next_event(uint32_t ev) {
    return get_next_event_mask(ev, 1 << evMouseDown);
}

static int get_key_event(uint32_t ev) {
    return get_next_event_mask(ev, (1 << evKeyDown) | (1 << evKeyUp) | (1 << evAutoKey));
}

static int find_window(Point pt, uint32_t *win) {
    uint32_t wp = sys_alloc(4);
    PUSH16(0);
    PUSH32(pt_to_l(pt));
    PUSH32(wp);
    TRAP(0xA92C);
    *win = RD32(wp);
    return (int16_t)POP16();
}

/* Each window keeps its whole content, even where another window covers it on screen, because
 * native windows can be stacked in any order the user chooses. */
static void test_covered_window_keeps_its_pixels(void) {
    uint32_t back = new_cwindow(mkrect(60, 40, 200, 240), "Back", 4, 0);
    uint32_t front = new_cwindow(mkrect(100, 100, 300, 340), "Front", 4, 0);
    paint_port_rect(back);
    CHECK(wm_content_pixel(back, 150, 100) == 0x000000);
    CHECK(wm_content_pixel(front, 10, 10) == 0xFFFFFF);
    dispose_window(front);
    dispose_window(back);
}

/* A window can sit partly past the edge of the Mac screen (dragged onto another monitor). */
static void test_window_draws_past_screen_edge(void) {
    uint32_t w = new_cwindow(mkrect(400, 560, 560, 760), "Edge", 4, 0);
    paint_port_rect(w);
    CHECK(wm_content_pixel(w, 150, 50) == 0x000000);
    dispose_window(w);
}

static void test_clipped_cicn_fast_path_matches_unclipped_pixels(void) {
    uint32_t full = new_cwindow(mkrect(60, 40, 160, 140), "Icon Full", 4, 0);
    uint32_t clipped = new_cwindow(mkrect(200, 200, 300, 300), "Icon Clipped", 4, 0);
    uint32_t icon = qd_get_cicn(30);
    CHECK(icon != 0);
    paint_port_rect(full);
    qd_plot_cicn(icon, mkrect(0, 0, 32, 32));
    paint_port_rect(clipped);
    qd_plot_cicn(icon, mkrect(-8, -8, 24, 24));
    int same = 1;
    for (int y = 0; y < 24; y++)
        for (int x = 0; x < 24; x++)
            if (wm_content_pixel(clipped, x, y) != wm_content_pixel(full, x + 8, y + 8)) same = 0;
    CHECK(same);
    dispose_window(clipped);
    dispose_window(full);
}

/* The native close button arrives as a mouse-down that FindWindow reports as the go-away box. */
static void test_native_close_reaches_track_go_away(void) {
    uint32_t w = new_cwindow(mkrect(60, 40, 200, 240), "Closable", 4, 1);
    uint32_t ev = sys_alloc(16);
    plat_post_mouse_down((Point){60, 40}, w, inGoAway, 0);
    CHECK(get_next_event(ev) && RD16(ev) == evMouseDown);
    uint32_t hit;
    CHECK(find_window(rd_pt(ev + 10), &hit) == inGoAway);
    CHECK(hit == w);
    PUSH16(0);
    PUSH32(w);
    PUSH32(RD32(ev + 10));
    TRAP(0xA91E);
    CHECK((POP16() >> 8) != 0);
    dispose_window(w);
}

/* A native resize arrives as a grow-box click; GrowWindow answers with the new size, clamped to
 * the limits the game passes. */
static void test_native_resize_reaches_grow_window(void) {
    uint32_t w = new_cwindow(mkrect(60, 40, 200, 240), "Map", 8, 1);
    uint32_t ev = sys_alloc(16), limits = sys_alloc(8);
    wr_rect(limits, mkrect(100, 100, 500, 900));
    plat_post_mouse_down((Point){60, 40}, w, inGrow, (600u << 16) | 700u);
    CHECK(get_next_event(ev) && RD16(ev) == evMouseDown);
    uint32_t hit;
    CHECK(find_window(rd_pt(ev + 10), &hit) == inGrow);
    CHECK(hit == w);
    PUSH32(0);
    PUSH32(w);
    PUSH32(RD32(ev + 10));
    PUSH32(limits);
    TRAP(0xA92B);
    CHECK(POP32() == ((500u << 16) | 700u));
    dispose_window(w);
}

/* A native menu choice arrives as a menu-bar click; MenuSelect answers with the chosen item. */
static void test_native_menu_reaches_menu_select(void) {
    uint32_t ev = sys_alloc(16);
    plat_post_mouse_down((Point){0, 0}, 0, inMenuBar, (2u << 16) | 3u);
    CHECK(get_next_event(ev) && RD16(ev) == evMouseDown);
    uint32_t hit;
    CHECK(find_window(rd_pt(ev + 10), &hit) == inMenuBar);
    PUSH32(0);
    PUSH32(RD32(ev + 10));
    TRAP(0xA93D);
    CHECK(POP32() == ((2u << 16) | 3u));
}

/* A click comes from one native window, which may be stacked differently from the Mac's list. */
static void test_click_belongs_to_the_window_it_landed_in(void) {
    uint32_t back = new_cwindow(mkrect(60, 40, 200, 240), "Back", 4, 0);
    uint32_t front = new_cwindow(mkrect(100, 100, 300, 340), "Front", 4, 0);
    uint32_t ev = sys_alloc(16);
    plat_post_mouse_down((Point){150, 150}, back, 0, 0);
    CHECK(get_next_event(ev) && RD16(ev) == evMouseDown);
    uint32_t hit;
    CHECK(find_window(rd_pt(ev + 10), &hit) == inContent);
    CHECK(hit == back);
    dispose_window(front);
    dispose_window(back);
}

/* Real native windows for the tests below; the Mac screen stays 640x480. */
static void use_native_windows(int on) {
    screen_fixed = true;
    plat_init(!on, 1);
}

static const WCHAR *find_native_title;
static HWND find_native_result;

static BOOL CALLBACK enum_native_window(HWND h, LPARAM lp) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId()) return TRUE;
    WCHAR title[256];
    GetWindowTextW(h, title, 256);
    if (!wcscmp(title, find_native_title)) {
        find_native_result = h;
        return FALSE;
    }
    return TRUE;
}

static HWND native_window(const char *title) {
    WCHAR w[256];
    MultiByteToWideChar(CP_ACP, 0, title, -1, w, 256);
    find_native_title = w;
    find_native_result = NULL;
    EnumWindows(enum_native_window, 0);
    return find_native_result;
}

static void typematic_key(HWND h, int vk, int ch, int repeat) {
    LPARAM lp = repeat ? (LPARAM)(1u << 30) : 0;
    SendMessageW(h, WM_KEYDOWN, (WPARAM)vk, lp);
    SendMessageW(h, WM_CHAR, (WPARAM)ch, lp);
}

static void flush_events(uint16_t mask) {
    D(0) = mask;
    TRAP(0xA032);
}

/* TickCount on the Mac counts 60 Hz ticks since boot; the game seeds its RNG from its low word.
 * At startup it must not be a tiny process-relative value, or launches collide on the same seed. */
static void test_tickcount_tracks_system_uptime(void) {
    use_native_windows(1);
    PUSH32(0);
    TRAP(0xA975);
    uint32_t actual = POP32();
    uint32_t expected = (uint32_t)(GetTickCount64() * 60 / 1000);
    int32_t delta = (int32_t)(actual - expected);
    CHECK(delta >= -120 && delta <= 1200);
    use_native_windows(0);
}

static void test_flush_events_clears_pending_autokey(void) {
    use_native_windows(1);
    uint32_t w = new_cwindow(mkrect(60, 40, 200, 240), "Flush Repeats", 4, 0);
    HWND h = native_window("Flush Repeats");
    CHECK(h != NULL);
    uint32_t ev = sys_alloc(16);
    typematic_key(h, 'H', 'h', 0);
    CHECK(get_key_event(ev) && RD16(ev) == evKeyDown);
    typematic_key(h, 'H', 'h', 1);
    flush_events(1 << evAutoKey);
    CHECK(!get_key_event(ev));
    dispose_window(w);
    use_native_windows(0);
}

static void test_autokey_repeats_do_not_accumulate_or_overtake_keyup(void) {
    use_native_windows(1);
    uint16_t event_mask = RD16(LM_SysEvtMask);
    WR16(LM_SysEvtMask, event_mask | (1 << evKeyUp));
    uint32_t w = new_cwindow(mkrect(60, 40, 200, 240), "Repeats", 4, 0);
    HWND h = native_window("Repeats");
    CHECK(h != NULL);
    uint32_t ev = sys_alloc(16);
    typematic_key(h, 'H', 'h', 0);
    CHECK(get_key_event(ev) && RD16(ev) == evKeyDown && (RD32(ev + 2) & 0xFF) == 'h');

    typematic_key(h, 'H', 'h', 1);
    typematic_key(h, 'H', 'h', 1);
    CHECK(get_key_event(ev) && RD16(ev) == evAutoKey);
    CHECK(!get_key_event(ev));

    typematic_key(h, 'H', 'h', 1);
    CHECK(get_key_event(ev) && RD16(ev) == evAutoKey);

    typematic_key(h, 'H', 'h', 1);
    typematic_key(h, 'J', 'j', 0);
    CHECK(get_key_event(ev) && RD16(ev) == evKeyDown && (RD32(ev + 2) & 0xFF) == 'j');
    CHECK(!get_key_event(ev));
    SendMessageW(h, WM_KEYUP, (WPARAM)'J', 0);
    CHECK(get_key_event(ev) && RD16(ev) == evKeyUp);

    typematic_key(h, 'H', 'h', 1);
    SendMessageW(h, WM_KEYUP, (WPARAM)'H', 0);
    CHECK(get_key_event(ev) && RD16(ev) == evKeyUp);
    CHECK(!get_key_event(ev));

    WR16(LM_SysEvtMask, event_mask);
    dispose_window(w);
    use_native_windows(0);
}

static void test_unmapped_keyup_cancels_pending_autokey(void) {
    use_native_windows(1);
    uint16_t event_mask = RD16(LM_SysEvtMask);
    WR16(LM_SysEvtMask, event_mask | (1 << evKeyUp));
    uint32_t w = new_cwindow(mkrect(60, 40, 200, 240), "Unmapped Repeats", 4, 0);
    HWND h = native_window("Unmapped Repeats");
    CHECK(h != NULL);
    uint32_t ev = sys_alloc(16);
    LPARAM repeat = (LPARAM)(1u << 30);

    SendMessageW(h, WM_KEYDOWN, VK_F5, repeat);
    SendMessageW(h, WM_CHAR, 'x', repeat);
    CHECK(get_key_event(ev) && RD16(ev) == evAutoKey);

    SendMessageW(h, WM_KEYDOWN, VK_F5, repeat);
    SendMessageW(h, WM_CHAR, 'x', repeat);
    SendMessageW(h, WM_KEYUP, VK_F5, 0);
    CHECK(get_key_event(ev) && RD16(ev) == evKeyUp);
    CHECK(!get_key_event(ev));

    WR16(LM_SysEvtMask, event_mask);
    dispose_window(w);
    use_native_windows(0);
}

static int close_box_enabled(HWND h) {
    if (!(GetWindowLongW(h, GWL_STYLE) & WS_SYSMENU)) return 0;
    UINT st = GetMenuState(GetSystemMenu(h, FALSE), SC_CLOSE, MF_BYCOMMAND);
    return st != (UINT)-1 && !(st & (MF_GRAYED | MF_DISABLED));
}

/* The menu bar goes to a window the user can close, ahead of an older panel without a close box. */
static void test_menu_bar_prefers_a_closable_window(void) {
    use_native_windows(1);
    uint32_t panel = new_cwindow(mkrect(60, 40, 200, 240), "Panel", 4, 0);
    uint32_t doc = new_cwindow(mkrect(100, 300, 300, 600), "Document", 4, 1);
    CHECK(wm_main_window() == doc);
    dispose_window(doc);
    dispose_window(panel);
    use_native_windows(0);
}

/* A main window without a Mac close box shows no working close button, and a close request from
 * Windows (Alt+F4) is ignored: neither the process nor the game hears of it. */
static void test_main_window_without_close_box_ignores_close(void) {
    use_native_windows(1);
    uint32_t w = new_cwindow(mkrect(60, 40, 200, 240), "Panel", 4, 0);
    HWND h = native_window("Panel");
    CHECK(h != NULL);
    CHECK(wm_main_window() == w);
    CHECK(!close_box_enabled(h));
    SendMessageW(h, WM_CLOSE, 0, 0);
    uint32_t ev = sys_alloc(16);
    CHECK(!get_next_event(ev));
    CHECK(IsWindow(h));
    dispose_window(w);
    use_native_windows(0);
}

#ifndef PW_RENDERFULLCONTENT
#define PW_RENDERFULLCONTENT 0x00000002
#endif

static uint32_t native_client_pixel(HWND h, int x, int y) {
    RECT wr;
    GetWindowRect(h, &wr);
    POINT co = {0, 0};
    ClientToScreen(h, &co);
    int width = wr.right - wr.left, height = wr.bottom - wr.top;
    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, width, height);
    HBITMAP old = (HBITMAP)SelectObject(dc, bmp);
    uint32_t rgb = 0;
    if (PrintWindow(h, dc, PW_RENDERFULLCONTENT) || PrintWindow(h, dc, 0)) {
        COLORREF c = GetPixel(dc, x + co.x - wr.left, y + co.y - wr.top);
        rgb = ((uint32_t)GetRValue(c) << 16) | ((uint32_t)GetGValue(c) << 8) | GetBValue(c);
    }
    SelectObject(dc, old);
    DeleteObject(bmp);
    DeleteDC(dc);
    ReleaseDC(NULL, screen);
    return rgb;
}

static void test_sdl_resize_gutter_is_not_stretched_pixels(void) {
    use_native_windows(1);
    enum { W = 200, H = 60 };
    uint32_t buf = sys_alloc(W * H * 4);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            PX_WR32(buf + (uint32_t)(y * W + x) * 4, x == W - 1 ? 0xFF0000 : 0x00FF00);
    int id = plat_win_create(0, 0, 1, "Resize Gutter");
    CHECK(id != 0);
    plat_win_set_frame(id, mkrect(20, 20, 20 + H, 20 + W), buf, W, H);
    plat_win_show(id, 1, 1);
    plat_present();
    HWND h = native_window("Resize Gutter");
    CHECK(h != NULL);
    RECT before, after, wr;
    GetClientRect(h, &before);
    GetWindowRect(h, &wr);
    SetWindowPos(h, NULL, 0, 0, wr.right - wr.left + 20, wr.bottom - wr.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    plat_pump(0);
    plat_flush_events();
    plat_win_dirty(id);
    plat_present();
    GetClientRect(h, &after);
    CHECK(after.right >= before.right + 10);
    CHECK(native_client_pixel(h, before.right + 5, before.bottom / 2) == 0xF0F0F0);
    plat_win_destroy(id);
    use_native_windows(0);
}

/* A main window with a Mac close box keeps a working close button, which asks the game. */
static void test_main_window_close_asks_the_game(void) {
    use_native_windows(1);
    uint32_t w = new_cwindow(mkrect(60, 40, 200, 240), "Closable", 4, 1);
    HWND h = native_window("Closable");
    CHECK(h != NULL);
    CHECK(wm_main_window() == w);
    CHECK(close_box_enabled(h));
    SendMessageW(h, WM_CLOSE, 0, 0);
    uint32_t ev = sys_alloc(16), hit;
    CHECK(get_next_event(ev) && RD16(ev) == evMouseDown);
    CHECK(find_window(rd_pt(ev + 10), &hit) == inGoAway && hit == w);
    dispose_window(w);
    use_native_windows(0);
}

typedef void (*TestFn)(void);
static const struct { const char *name; TestFn fn; } tests[] = {
    {"hr_copy_of_empty_region", test_hr_copy_of_empty_region},
    {"hr_ops", test_hr_ops},
    {"nfnt_text_draws_pixels", test_nfnt_text_draws_pixels},
    {"srccopy_text_erases_cell_background", test_srccopy_text_erases_cell_background},
    {"strs_pool_is_loaded", test_strs_pool_is_loaded},
    {"modal_dialog_click_hits_button", test_modal_dialog_click_hits_button},
    {"dialog_icon_item_is_drawn", test_dialog_icon_item_is_drawn},
    {"copymask_1bit_uses_port_colors", test_copymask_1bit_uses_port_colors},
    {"copymask_fast_path_does_not_write_outside_destination", test_copymask_fast_path_does_not_write_outside_destination},
    {"copymask_fast_path_respects_source_and_mask_widths", test_copymask_fast_path_respects_source_and_mask_widths},
    {"covered_window_keeps_its_pixels", test_covered_window_keeps_its_pixels},
    {"window_draws_past_screen_edge", test_window_draws_past_screen_edge},
    {"clipped_cicn_fast_path_matches_unclipped_pixels", test_clipped_cicn_fast_path_matches_unclipped_pixels},
    {"native_close_reaches_track_go_away", test_native_close_reaches_track_go_away},
    {"native_resize_reaches_grow_window", test_native_resize_reaches_grow_window},
    {"native_menu_reaches_menu_select", test_native_menu_reaches_menu_select},
    {"click_belongs_to_the_window_it_landed_in", test_click_belongs_to_the_window_it_landed_in},
    {"tickcount_tracks_system_uptime", test_tickcount_tracks_system_uptime},
    {"flush_events_clears_pending_autokey", test_flush_events_clears_pending_autokey},
    {"autokey_repeats_do_not_accumulate_or_overtake_keyup", test_autokey_repeats_do_not_accumulate_or_overtake_keyup},
    {"unmapped_keyup_cancels_pending_autokey", test_unmapped_keyup_cancels_pending_autokey},
    {"menu_bar_prefers_a_closable_window", test_menu_bar_prefers_a_closable_window},
    {"sdl_resize_gutter_is_not_stretched_pixels", test_sdl_resize_gutter_is_not_stretched_pixels},
    {"main_window_close_asks_the_game", test_main_window_close_asks_the_game},
    {"main_window_without_close_box_ignores_close", test_main_window_without_close_box_ignores_close},
};

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    rt_init(true, 1, NULL);
    PUSH32(0x00F00000u - 0x1000u);
    TRAP(0xA86E);
    TRAP(0xA8FE);
    TRAP(0xA912);
    TRAP(0xA930);
    PUSH32(0);
    TRAP(0xA97B);
    for (size_t i = 0; i < sizeof tests / sizeof tests[0]; i++) {
        int before = failures;
        tests[i].fn();
        fprintf(stderr, "%s %s\n", failures == before ? "PASS" : "FAIL", tests[i].name);
    }
    fprintf(stderr, "%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
