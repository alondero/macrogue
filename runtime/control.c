/* Control Manager: push buttons, check boxes, radio buttons, scroll bars. */
#include "wm.h"

#define C_NEXT 0
#define C_OWNER 4
#define C_RECT 8
#define C_VIS 16
#define C_HILITE 17
#define C_VALUE 18
#define C_MIN 20
#define C_MAX 22
#define C_DEFPROC 24
#define C_DATA 28
#define C_ACTION 32
#define C_REFCON 36
#define C_TITLE 40

enum { inButton = 10, inCheckBox = 11, inUpButton = 20, inDownButton = 21, inPageUp = 22, inPageDown = 23, inThumb = 129 };

static uint32_t cp(uint32_t c) { return deref(c); }
static int ctl_proc(uint32_t c) { return (int)(RD32(cp(c) + C_DEFPROC) & 0xFFFF); }
#define KIND_POPUP 1008
static int ctl_kind(uint32_t c) {
    int p = ctl_proc(c);
    if (p >= 1008 && p < 1024) return KIND_POPUP;
    p &= ~8;
    return p >= 16 ? 16 : p;
}
static uint32_t popup_menu(uint32_t c) { return RD32(deref(RD32(cp(c) + C_DATA))); }
static Rect ctl_rect(uint32_t c) { return rd_rect(cp(c) + C_RECT); }
static int16_t ctl_val(uint32_t c, int off) { return (int16_t)RD16(cp(c) + off); }

static int sb_vertical(Rect r) { return (r.bottom - r.top) > (r.right - r.left); }

static Rect thumb_rect(uint32_t c) {
    Rect r = ctl_rect(c);
    int mn = ctl_val(c, C_MIN), mx = ctl_val(c, C_MAX), v = ctl_val(c, C_VALUE);
    if (sb_vertical(r)) {
        int track = (r.bottom - r.top) - 2 * 16 - 16;
        int pos = mx > mn ? (v - mn) * track / (mx - mn) : 0;
        return mkrect(r.top + 16 + pos, r.left + 1, r.top + 16 + pos + 16, r.right - 1);
    }
    int track = (r.right - r.left) - 2 * 16 - 16;
    int pos = mx > mn ? (v - mn) * track / (mx - mn) : 0;
    return mkrect(r.top + 1, r.left + 16 + pos, r.bottom - 1, r.left + 16 + pos + 16);
}

static void draw_arrow(DrawCtx *c, Rect b, int dir, int hil, int active) {
    ctx_solid_rect(c, b, hil ? 0 : 0xFFFFFF);
    ctx_frame_rect(c, b, 1, 1, 0);
    if (!active) return;
    int cx = (b.left + b.right) / 2, cy = (b.top + b.bottom) / 2;
    uint32_t col = hil ? 0xFFFFFF : 0;
    for (int i = 0; i < 5; i++) {
        switch (dir) {
        case 0: ctx_solid_rect(c, mkrect(cy - 3 + i, cx - i, cy - 2 + i, cx + i + 1), col); break;
        case 1: ctx_solid_rect(c, mkrect(cy + 2 - i, cx - i, cy + 3 - i, cx + i + 1), col); break;
        case 2: ctx_solid_rect(c, mkrect(cy - i, cx - 3 + i, cy + i + 1, cx - 2 + i), col); break;
        default: ctx_solid_rect(c, mkrect(cy - i, cx + 2 - i, cy + i + 1, cx + 3 - i), col); break;
        }
    }
}

static void draw_control(uint32_t c, int hilite_part) {
    uint32_t p = cp(c);
    if (!p || !RD8(p + C_VIS)) return;
    uint32_t w = RD32(p + C_OWNER);
    DrawCtx d;
    ctx_from_port(&d, w);
    Rect r = ctl_rect(c);
    int hil = RD8(p + C_HILITE);
    int inactive = hil == 255;
    char title[256];
    pstr_to_c(p + C_TITLE, title, sizeof title);
    int font = (ctl_proc(c) & 8) ? (int16_t)RD16(w + PORT_TXFONT) : 0;
    int size = (ctl_proc(c) & 8) ? (int16_t)RD16(w + PORT_TXSIZE) : 12;
    int tw = text_width(font, size, 0, (const uint8_t *)title, (int)strlen(title));
    uint32_t textcol = inactive ? 0x888888 : 0;
    int kind = ctl_kind(c);
    if (kind == 0) {
        int pressed = hil == inButton || hilite_part == inButton;
        Pat solid = pat_solid_black();
        uint32_t fg = d.fg;
        d.fg = pressed ? 0 : 0xFFFFFF;
        ctx_round_rect(&d, r, 16, 16, &solid, 8, 0, 1);
        d.fg = 0;
        ctx_round_rect(&d, r, 16, 16, &solid, 8, 1, 1);
        d.fg = pressed ? 0xFFFFFF : textcol;
        ctx_draw_text(&d, (r.left + r.right - tw) / 2, (r.top + r.bottom) / 2 + 4, (const uint8_t *)title, (int)strlen(title), font, size, 0, 1);
        d.fg = fg;
    } else if (kind == 1 || kind == 2) {
        int cy = (r.top + r.bottom) / 2;
        Rect box = mkrect(cy - 6, r.left + 2, cy + 6, r.left + 14);
        ctx_solid_rect(&d, r, port_bk(w));
        Pat solid = pat_solid_black();
        uint32_t fg = d.fg;
        int pressed = hilite_part == inCheckBox || hil == inCheckBox;
        if (kind == 1) {
            ctx_solid_rect(&d, box, 0xFFFFFF);
            ctx_frame_rect(&d, box, pressed ? 2 : 1, pressed ? 2 : 1, inactive ? 0x888888 : 0);
            if (ctl_val(c, C_VALUE)) {
                d.fg = 0;
                ctx_line(&d, box.left, box.top, box.right - 1, box.bottom - 1, 1, 1, &solid, 8);
                ctx_line(&d, box.right - 1, box.top, box.left, box.bottom - 1, 1, 1, &solid, 8);
            }
        } else {
            d.fg = 0xFFFFFF;
            ctx_oval(&d, box, &solid, 8, 0, 1);
            d.fg = inactive ? 0x888888 : 0;
            ctx_oval(&d, box, &solid, 8, 1, pressed ? 2 : 1);
            if (ctl_val(c, C_VALUE)) ctx_oval(&d, mkrect(box.top + 3, box.left + 3, box.bottom - 3, box.right - 3), &solid, 8, 0, 1);
        }
        d.fg = textcol;
        ctx_draw_text(&d, r.left + 18, cy + 5, (const uint8_t *)title, (int)strlen(title), font, size, 0, 1);
        d.fg = fg;
    } else if (kind == KIND_POPUP) {
        uint32_t m = popup_menu(c);
        char t[256];
        menu_item_text(m, ctl_val(c, C_VALUE), t, sizeof t);
        int cy = (r.top + r.bottom) / 2;
        Rect box = mkrect(cy - 9, r.left, cy + 9, r.right - 1);
        ctx_solid_rect(&d, mkrect(box.top, box.left, box.bottom + 1, box.right + 1), port_bk(w));
        ctx_solid_rect(&d, box, hilite_part ? 0 : 0xFFFFFF);
        ctx_frame_rect(&d, box, 1, 1, 0);
        ctx_solid_rect(&d, mkrect(box.bottom, box.left + 2, box.bottom + 1, box.right + 1), 0);
        ctx_solid_rect(&d, mkrect(box.top + 2, box.right, box.bottom + 1, box.right + 1), 0);
        uint32_t fg = d.fg;
        d.fg = hilite_part ? 0xFFFFFF : textcol;
        ctx_draw_text(&d, box.left + 8, box.bottom - 5, (const uint8_t *)t, (int)strlen(t), font, size, 0, 1);
        for (int i = 0; i < 5; i++)
            ctx_solid_rect(&d, mkrect(cy - 2 + i, box.right - 16 + i, cy - 1 + i, box.right - 6 - i), d.fg);
        d.fg = fg;
    } else {
        int vert = sb_vertical(r);
        int active = !inactive && ctl_val(c, C_MAX) > ctl_val(c, C_MIN);
        ctx_frame_rect(&d, r, 1, 1, 0);
        Rect a1, a2, track;
        if (vert) {
            a1 = mkrect(r.top, r.left, r.top + 16, r.right);
            a2 = mkrect(r.bottom - 16, r.left, r.bottom, r.right);
            track = mkrect(r.top + 16, r.left + 1, r.bottom - 16, r.right - 1);
        } else {
            a1 = mkrect(r.top, r.left, r.bottom, r.left + 16);
            a2 = mkrect(r.top, r.right - 16, r.bottom, r.right);
            track = mkrect(r.top + 1, r.left + 16, r.bottom - 1, r.right - 16);
        }
        if (active) {
            Pat gray = pat_solid_black();
            static const uint8_t g[8] = {0x88, 0x22, 0x88, 0x22, 0x88, 0x22, 0x88, 0x22};
            memcpy(gray.bits, g, 8);
            uint32_t fg = d.fg, bk = d.bk;
            d.fg = 0x555555;
            d.bk = 0xFFFFFF;
            ctx_fill_rect(&d, track, &gray, 8);
            d.fg = fg;
            d.bk = bk;
            Rect t = thumb_rect(c);
            ctx_solid_rect(&d, t, 0xFFFFFF);
            ctx_frame_rect(&d, t, 1, 1, 0);
        } else {
            ctx_solid_rect(&d, track, 0xFFFFFF);
        }
        draw_arrow(&d, a1, vert ? 0 : 2, hilite_part == inUpButton, active);
        draw_arrow(&d, a2, vert ? 1 : 3, hilite_part == inDownButton, active);
    }
    ctx_free(&d);
}

void ctl_draw_all(uint32_t w) {
    for (uint32_t c = RD32(w + W_CTLLIST); c; c = RD32(cp(c) + C_NEXT)) draw_control(c, 0);
}

static void dispose_control(uint32_t c) {
    if (ctl_kind(c) == KIND_POPUP && RD32(cp(c) + C_DATA)) mm_dispose_handle(RD32(cp(c) + C_DATA));
    uint32_t w = RD32(cp(c) + C_OWNER);
    uint32_t prev = 0;
    for (uint32_t x = RD32(w + W_CTLLIST); x; prev = x, x = RD32(cp(x) + C_NEXT))
        if (x == c) {
            if (prev) WR32(cp(prev) + C_NEXT, RD32(cp(c) + C_NEXT));
            else WR32(w + W_CTLLIST, RD32(cp(c) + C_NEXT));
            break;
        }
    mm_dispose_handle(c);
}

void ctl_dispose_all(uint32_t w) {
    while (RD32(w + W_CTLLIST)) dispose_control(RD32(w + W_CTLLIST));
}

uint32_t ctl_new(uint32_t w, Rect r, const char *title, int vis, int value, int min, int max, int proc, uint32_t refcon) {
    uint32_t c = mm_new_handle(C_TITLE + 256);
    uint32_t p = cp(c);
    WR32(p + C_OWNER, w);
    wr_rect(p + C_RECT, r);
    WR8(p + C_VIS, vis ? 255 : 0);
    WR16(p + C_VALUE, (uint16_t)value);
    WR16(p + C_MIN, (uint16_t)min);
    WR16(p + C_MAX, (uint16_t)max);
    WR32(p + C_DEFPROC, (uint32_t)proc & 0xFFFF);
    WR32(p + C_REFCON, refcon);
    c_to_pstr(title, p + C_TITLE);
    if (proc >= 1008 && proc < 1024) {
        uint32_t m = menu_load((int16_t)min);
        uint32_t data = mm_new_handle(6);
        p = cp(c);
        WR32(deref(data), m);
        WR16(deref(data) + 4, (uint16_t)min);
        WR32(p + C_DATA, data);
        WR16(p + C_MIN, 1);
        WR16(p + C_MAX, (uint16_t)(m ? menu_count_items(m) : 0));
        WR16(p + C_VALUE, (uint16_t)(value > 0 ? value : 1));
    }
    /* append to end of list */
    uint32_t last = RD32(w + W_CTLLIST);
    if (!last) WR32(w + W_CTLLIST, c);
    else {
        while (RD32(cp(last) + C_NEXT)) last = RD32(cp(last) + C_NEXT);
        WR32(cp(last) + C_NEXT, c);
    }
    if (vis) draw_control(c, 0);
    return c;
}

static int test_control(uint32_t c, Point pt) {
    uint32_t p = cp(c);
    if (!RD8(p + C_VIS) || RD8(p + C_HILITE) == 255) return 0;
    Rect r = ctl_rect(c);
    if (!pt_in_rect(pt, r)) return 0;
    int kind = ctl_kind(c);
    if (kind == 0) return inButton;
    if (kind == KIND_POPUP) return inButton + 1;
    if (kind == 1 || kind == 2) return inCheckBox;
    if (ctl_val(c, C_MAX) <= ctl_val(c, C_MIN)) return 0;
    int vert = sb_vertical(r);
    int pos = vert ? pt.v - r.top : pt.h - r.left;
    int len = vert ? r.bottom - r.top : r.right - r.left;
    if (pos < 16) return inUpButton;
    if (pos >= len - 16) return inDownButton;
    Rect t = thumb_rect(c);
    if (pt_in_rect(pt, t)) return inThumb;
    int tpos = vert ? t.top - r.top : t.left - r.left;
    return pos < tpos ? inPageUp : inPageDown;
}

static void set_value(uint32_t c, int v) {
    int mn = ctl_val(c, C_MIN), mx = ctl_val(c, C_MAX);
    if (v < mn) v = mn;
    if (v > mx) v = mx;
    WR16(cp(c) + C_VALUE, (uint16_t)v);
    draw_control(c, 0);
}

static void call_action(uint32_t c, uint32_t action, int part) {
    if (!action || action == 0xFFFFFFFFu) return;
    PUSH32(c);
    PUSH16((uint32_t)part);
    call68k(action);
}

static Point local_mouse(uint32_t w) { return wm_to_local(w, plat_mouse()); }

static int track_control(uint32_t c, Point start, uint32_t action) {
    uint32_t w = RD32(cp(c) + C_OWNER);
    int part = test_control(c, start);
    if (!part) return 0;
    if (action == 0xFFFFFFFFu) action = RD32(cp(c) + C_ACTION);
    if (ctl_kind(c) == KIND_POPUP) {
        Rect r = ctl_rect(c);
        Point tl = wm_to_global(w, (Point){r.top, r.left}), br = wm_to_global(w, (Point){r.bottom, r.right});
        draw_control(c, 1);
        int sel = menu_popup_select(popup_menu(c), mkrect(tl.v, tl.h, br.v, br.h), ctl_val(c, C_VALUE));
        draw_control(c, 0);
        if (sel > 0) set_value(c, sel);
        return sel > 0 ? part : 0;
    }
    if (part == inThumb) {
        Rect r = ctl_rect(c);
        int vert = sb_vertical(r);
        int mn = ctl_val(c, C_MIN), mx = ctl_val(c, C_MAX), v0 = ctl_val(c, C_VALUE);
        int track = (vert ? r.bottom - r.top : r.right - r.left) - 48;
        int nv = v0;
        while (plat_button()) {
            wm_track_pump();
            Point m = local_mouse(w);
            int d = vert ? m.v - start.v : m.h - start.h;
            nv = track > 0 ? v0 + d * (mx - mn) / track : v0;
            if (nv != ctl_val(c, C_VALUE)) set_value(c, nv);
        }
        return inThumb;
    }
    int inside = 1, was = -1;
    uint32_t next_repeat = plat_ticks();
    int first = 1;
    for (;;) {
        Point m = local_mouse(w);
        inside = test_control(c, m) == part;
        if (inside != was) {
            draw_control(c, inside ? part : 0);
            was = inside;
        }
        if (inside && part >= inUpButton && part <= inPageDown && plat_ticks() >= next_repeat) {
            call_action(c, action, part);
            next_repeat = plat_ticks() + (first ? 20 : 3);
            first = 0;
        } else if (inside && part < inUpButton && action && action != 0xFFFFFFFFu) {
            /* button action procs take no parameters */
            call68k(action);
        }
        if (!plat_button()) break;
        wm_track_pump();
    }
    draw_control(c, 0);
    return inside ? part : 0;
}

/* ---- traps ------------------------------------------------------------------------------------ */
static void t_NewControl(uint32_t op) {
    (void)op;
    uint32_t refcon = pop_l();
    int16_t proc = pop_w(), max = pop_w(), min = pop_w(), value = pop_w();
    int vis = pop_bool();
    uint32_t title = pop_l();
    Rect r = rd_rect(pop_l());
    uint32_t w = pop_l();
    char t[256];
    pstr_to_c(title, t, sizeof t);
    ret_l(ctl_new(w, r, t, vis, value, min, max, proc, refcon));
}
static void t_GetNewControl(uint32_t op) {
    (void)op;
    uint32_t w = pop_l();
    int16_t id = pop_w();
    uint32_t len;
    const uint8_t *d = rsrc_raw(FOURCC('C', 'N', 'T', 'L'), id, &len);
    if (!d) { ret_l(0); return; }
#define B16(o) ((int16_t)((d[o] << 8) | d[(o) + 1]))
    Rect r = mkrect(B16(0), B16(2), B16(4), B16(6));
    char t[256];
    int n = d[22];
    memcpy(t, d + 23, n);
    t[n] = 0;
    uint32_t refcon = ((uint32_t)d[18] << 24) | ((uint32_t)d[19] << 16) | ((uint32_t)d[20] << 8) | d[21];
    ret_l(ctl_new(w, r, t, B16(10) != 0, B16(8), B16(14), B16(12), B16(16), refcon));
#undef B16
}
static void t_DisposeControl(uint32_t op) { (void)op; dispose_control(pop_l()); }
static void t_KillControls(uint32_t op) { (void)op; ctl_dispose_all(pop_l()); }
static void t_DrawControls(uint32_t op) { (void)op; ctl_draw_all(pop_l()); }
static void t_UpdateControls(uint32_t op) { (void)op; pop_l(); ctl_draw_all(pop_l()); }
static void t_Draw1Control(uint32_t op) { (void)op; draw_control(pop_l(), 0); }
static void t_ShowControl(uint32_t op) {
    (void)op;
    uint32_t c = pop_l();
    WR8(cp(c) + C_VIS, 255);
    draw_control(c, 0);
}
static void t_HideControl(uint32_t op) {
    (void)op;
    uint32_t c = pop_l();
    if (!RD8(cp(c) + C_VIS)) return;
    WR8(cp(c) + C_VIS, 0);
    uint32_t w = RD32(cp(c) + C_OWNER);
    DrawCtx d;
    ctx_from_port(&d, w);
    Pat bk = port_bk_pat(w);
    ctx_fill_rect(&d, ctl_rect(c), &bk, 8);
    pat_free(&bk);
    ctx_free(&d);
}
static void t_HiliteControl(uint32_t op) {
    (void)op;
    int16_t h = pop_w();
    uint32_t c = pop_l();
    WR8(cp(c) + C_HILITE, (uint8_t)h);
    draw_control(c, 0);
}
static void t_MoveControl(uint32_t op) {
    (void)op;
    int16_t v = pop_w(), h = pop_w();
    uint32_t c = pop_l();
    Rect r = ctl_rect(c);
    wr_rect(cp(c) + C_RECT, rect_offset(r, h - r.left, v - r.top));
    draw_control(c, 0);
}
static void t_SizeControl(uint32_t op) {
    (void)op;
    int16_t hh = pop_w(), ww = pop_w();
    uint32_t c = pop_l();
    Rect r = ctl_rect(c);
    wr_rect(cp(c) + C_RECT, mkrect(r.top, r.left, r.top + hh, r.left + ww));
    draw_control(c, 0);
}
static void t_SetCTitle(uint32_t op) {
    (void)op;
    uint32_t s = pop_l(), c = pop_l();
    memcpy(mem + cp(c) + C_TITLE, mem + s, RD8(s) + 1);
    draw_control(c, 0);
}
static void t_GetCTitle(uint32_t op) {
    (void)op;
    uint32_t s = pop_l(), c = pop_l();
    memcpy(mem + s, mem + cp(c) + C_TITLE, RD8(cp(c) + C_TITLE) + 1);
}
static void t_GetCtlValue(uint32_t op) { (void)op; ret_w(RD16(cp(pop_l()) + C_VALUE)); }
static void t_GetCtlMin(uint32_t op) { (void)op; ret_w(RD16(cp(pop_l()) + C_MIN)); }
static void t_GetCtlMax(uint32_t op) { (void)op; ret_w(RD16(cp(pop_l()) + C_MAX)); }
static void t_SetCtlValue(uint32_t op) { (void)op; int16_t v = pop_w(); set_value(pop_l(), v); }
static void t_SetCtlMin(uint32_t op) {
    (void)op;
    int16_t v = pop_w();
    uint32_t c = pop_l();
    WR16(cp(c) + C_MIN, (uint16_t)v);
    set_value(c, ctl_val(c, C_VALUE));
}
static void t_SetCtlMax(uint32_t op) {
    (void)op;
    int16_t v = pop_w();
    uint32_t c = pop_l();
    if (v < ctl_val(c, C_MIN)) v = ctl_val(c, C_MIN);
    WR16(cp(c) + C_MAX, (uint16_t)v);
    set_value(c, ctl_val(c, C_VALUE));
}
static void t_GetCRefCon(uint32_t op) { (void)op; ret_l(RD32(cp(pop_l()) + C_REFCON)); }
static void t_SetCRefCon(uint32_t op) { (void)op; uint32_t v = pop_l(); WR32(cp(pop_l()) + C_REFCON, v); }
static void t_GetCtlAction(uint32_t op) { (void)op; ret_l(RD32(cp(pop_l()) + C_ACTION)); }
static void t_SetCtlAction(uint32_t op) { (void)op; uint32_t v = pop_l(); WR32(cp(pop_l()) + C_ACTION, v); }
static void t_TestControl(uint32_t op) {
    (void)op;
    Point pt = pt_from_l(pop_l());
    ret_w((uint16_t)test_control(pop_l(), pt));
}
static void t_FindControl(uint32_t op) {
    (void)op;
    uint32_t out = pop_l(), w = pop_l();
    Point pt = pt_from_l(pop_l());
    WR32(out, 0);
    if (!RD8(w + W_VISIBLE)) { ret_w(0); return; }
    for (uint32_t c = RD32(w + W_CTLLIST); c; c = RD32(cp(c) + C_NEXT)) {
        int part = test_control(c, pt);
        if (part) { WR32(out, c); ret_w((uint16_t)part); return; }
    }
    ret_w(0);
}
static void t_TrackControl(uint32_t op) {
    (void)op;
    uint32_t action = pop_l();
    Point pt = pt_from_l(pop_l());
    uint32_t c = pop_l();
    ret_w((uint16_t)track_control(c, pt, action));
}
static void t_DragControl(uint32_t op) { (void)op; pop_w(); pop_l(); pop_l(); pop_l(); pop_l(); }

void ctl_register(void) {
    TB(0xA954, t_NewControl);
    TB(0xA9BE, t_GetNewControl);
    TB(0xA955, t_DisposeControl);
    TB(0xA956, t_KillControls);
    TB(0xA969, t_DrawControls);
    TB(0xA953, t_UpdateControls);
    TB(0xA96D, t_Draw1Control);
    TB(0xA957, t_ShowControl);
    TB(0xA958, t_HideControl);
    TB(0xA95D, t_HiliteControl);
    TB(0xA959, t_MoveControl);
    TB(0xA95C, t_SizeControl);
    TB(0xA95F, t_SetCTitle);
    TB(0xA95E, t_GetCTitle);
    TB(0xA960, t_GetCtlValue);
    TB(0xA961, t_GetCtlMin);
    TB(0xA962, t_GetCtlMax);
    TB(0xA963, t_SetCtlValue);
    TB(0xA964, t_SetCtlMin);
    TB(0xA965, t_SetCtlMax);
    TB(0xA95A, t_GetCRefCon);
    TB(0xA95B, t_SetCRefCon);
    TB(0xA96A, t_GetCtlAction);
    TB(0xA96B, t_SetCtlAction);
    TB(0xA966, t_TestControl);
    TB(0xA96C, t_FindControl);
    TB(0xA968, t_TrackControl);
    TB(0xA967, t_DragControl);
}

/* used by dialog.c */
int ctl_track(uint32_t c, Point pt) { return track_control(c, pt, 0); }
void ctl_redraw(uint32_t c, int part) { draw_control(c, part); }
int ctl_test(uint32_t c, Point pt) { return test_control(c, pt); }
void ctl_set_rect(uint32_t c, Rect r) { wr_rect(cp(c) + C_RECT, r); }
