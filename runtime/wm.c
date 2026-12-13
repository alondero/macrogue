/* Window Manager: window list, frames, visible/update region bookkeeping, tracking. */
#include "wm.h"

typedef struct {
    uint32_t w;
    int owns_storage;
    HRgn vis_struct, vis_cont;  /* global, as of last layout */
    Rect user_state;
    int zoomed;
} WinInfo;

#define MAXWIN 64
static WinInfo wins[MAXWIN];
static int nwins;
static HRgn desk_vis;
static int desk_init;
static uint32_t wmgr_port;

typedef struct { uint32_t w; int activate; } PendingAct;
static PendingAct pending[16];
static int npending;
static uint32_t last_front;

#define DESK_RGB 0x7A8AA8u

static WinInfo *info(uint32_t w) {
    for (int i = 0; i < nwins; i++)
        if (wins[i].w == w) return &wins[i];
    return NULL;
}

uint32_t wm_front(void) {
    for (uint32_t w = RD32(LM_WindowList); w; w = RD32(w + W_NEXT))
        if (RD8(w + W_VISIBLE)) return w;
    return 0;
}

int wm_proc_id(uint32_t w) { return (int)(RD32(w + W_DEFPROC) & 0xFFFF); }

static int is_doc(int proc) {
    int v = proc & 0xF0 ? proc : proc;
    return v == 0 || v == 4 || v == 8 || v == 12 || (v >= 16 && v < 32);
}

Rect wm_content_global(uint32_t w) { return rgn_bbox(RD32(w + W_CONT)); }

static Rect struct_rect(int proc, Rect c) {
    switch (proc) {
    case 1: return mkrect(c.top - 8, c.left - 8, c.bottom + 8, c.right + 8);
    case 2: return mkrect(c.top - 1, c.left - 1, c.bottom + 1, c.right + 1);
    case 3: return mkrect(c.top - 1, c.left - 1, c.bottom + 3, c.right + 3);
    case 5: return mkrect(c.top - 22, c.left - 4, c.bottom + 5, c.right + 5);
    default: return mkrect(c.top - 19, c.left - 1, c.bottom + 2, c.right + 2);
    }
}

static int has_title(int proc) { return is_doc(proc) || proc == 5; }
static int has_grow(int proc) { return proc == 0 || proc == 8; }
static int has_zoom(int proc) { return proc == 8 || proc == 12; }

static Rect title_rect(uint32_t w) {
    Rect s = rgn_bbox(RD32(w + W_STRUC));
    return mkrect(s.top + 1, s.left + 1, s.top + 19, s.right - (wm_proc_id(w) == 5 ? 2 : 2));
}

static Rect close_rect(uint32_t w) {
    Rect t = title_rect(w);
    return mkrect(t.top + 3, t.left + 7, t.top + 14, t.left + 18);
}

static Rect zoom_rect(uint32_t w) {
    Rect t = title_rect(w);
    return mkrect(t.top + 3, t.right - 18, t.top + 14, t.right - 7);
}

static void calc_regions(uint32_t w) {
    Rect c = wm_content_global(w);
    rgn_set_rect(RD32(w + W_STRUC), struct_rect(wm_proc_id(w), c));
}

/* ---- drawing ------------------------------------------------------------------------- */
static void draw_frame(WinInfo *wi) {
    uint32_t w = wi->w;
    if (!RD8(w + W_VISIBLE)) return;
    int proc = wm_proc_id(w);
    HRgn clip;
    hr_init(&clip);
    HRgn cont;
    hr_init(&cont);
    hr_from_mac(&cont, RD32(w + W_CONT));
    hr_op(&clip, &wi->vis_struct, &cont, HR_DIFF);
    hr_free(&cont);
    if (hr_is_empty(&clip)) { hr_free(&clip); return; }
    DrawCtx c;
    ctx_screen(&c, &clip);
    hr_free(&clip);
    Rect s = rgn_bbox(RD32(w + W_STRUC));
    Rect ct = wm_content_global(w);
    int hil = RD8(w + W_HILITED);
    if (proc == 1) {
        ctx_solid_rect(&c, s, 0xFFFFFF);
        ctx_frame_rect(&c, s, 1, 1, 0);
        ctx_frame_rect(&c, mkrect(s.top + 3, s.left + 3, s.bottom - 3, s.right - 3), 2, 2, 0);
    } else if (proc == 2) {
        ctx_frame_rect(&c, s, 1, 1, 0);
    } else if (proc == 3) {
        Rect f = mkrect(s.top, s.left, s.bottom - 2, s.right - 2);
        ctx_frame_rect(&c, f, 1, 1, 0);
        ctx_solid_rect(&c, mkrect(f.bottom, f.left + 2, s.bottom, s.right), 0);
        ctx_solid_rect(&c, mkrect(f.top + 2, f.right, s.bottom, s.right), 0);
    } else {
        Rect f = mkrect(s.top, s.left, s.bottom - 1, s.right - 1);
        ctx_solid_rect(&c, f, 0xDDDDDD);
        ctx_frame_rect(&c, f, 1, 1, 0);
        ctx_solid_rect(&c, mkrect(f.bottom, f.left + 1, s.bottom, s.right), 0x000000);
        ctx_solid_rect(&c, mkrect(f.top + 1, f.right, s.bottom, s.right), 0x000000);
        Rect t = title_rect(w);
        ctx_solid_rect(&c, mkrect(t.bottom, t.left, t.bottom + 1, t.right), 0);
        if (proc == 5) ctx_frame_rect(&c, mkrect(ct.top - 1, ct.left - 1, ct.bottom + 1, ct.right + 1), 1, 1, 0);
        char title[256];
        pstr_to_c(deref(RD32(w + W_TITLE)), title, sizeof title);
        int tw = text_width(0, 12, 0, (const uint8_t *)title, (int)strlen(title));
        int mid = (t.left + t.right) / 2;
        if (hil) {
            for (int y = t.top + 3; y < t.bottom - 3; y += 2) ctx_solid_rect(&c, mkrect(y, t.left + 2, y + 1, t.right - 2), 0x777777);
            if (RD8(w + W_GOAWAY) && proc != 5) {
                Rect cb = close_rect(w);
                ctx_solid_rect(&c, mkrect(cb.top - 1, cb.left - 1, cb.bottom + 1, cb.right + 1), 0xDDDDDD);
                ctx_frame_rect(&c, cb, 1, 1, 0);
            }
            if (has_zoom(proc)) {
                Rect zb = zoom_rect(w);
                ctx_solid_rect(&c, mkrect(zb.top - 1, zb.left - 1, zb.bottom + 1, zb.right + 1), 0xDDDDDD);
                ctx_frame_rect(&c, zb, 1, 1, 0);
                ctx_frame_rect(&c, mkrect(zb.top, zb.left, zb.top + 6, zb.left + 6), 1, 1, 0);
            }
            if (tw) ctx_solid_rect(&c, mkrect(t.top + 1, mid - tw / 2 - 6, t.bottom - 1, mid + tw / 2 + 6), 0xDDDDDD);
        }
        if (tw) ctx_draw_text(&c, mid - tw / 2, t.top + 14, (const uint8_t *)title, (int)strlen(title), 0, 12, 0, 1);
    }
    ctx_free(&c);
}

static void paint_desk(const HRgn *r) {
    if (hr_is_empty(r)) return;
    DrawCtx c;
    ctx_screen(&c, r);
    ctx_solid_rect(&c, mkrect(0, 0, SCREEN_H, SCREEN_W), DESK_RGB);
    ctx_free(&c);
}

/* ---- layout ------------------------------------------------------------------------------ */
static void set_port_vis(uint32_t w, const HRgn *vc) {
    Rect ct = wm_content_global(w);
    HRgn local;
    hr_init(&local);
    hr_copy(&local, vc);
    hr_offset(&local, -ct.left, -ct.top);
    hr_to_mac(&local, RD32(w + 24));
    hr_free(&local);
}

static void layout(uint32_t moved, int dh, int dv) {
    if (!desk_init) {
        hr_init(&desk_vis);
        desk_init = 1;
    }
    HRgn covered, newdesk;
    hr_init(&covered);
    hr_init(&newdesk);
    hr_from_rect(&covered, mkrect(0, 0, MBAR_H, SCREEN_W));
    HRgn nvs[MAXWIN], nvc[MAXWIN];
    uint32_t order[MAXWIN];
    int n = 0;
    for (uint32_t w = RD32(LM_WindowList); w && n < MAXWIN; w = RD32(w + W_NEXT)) {
        WinInfo *wi = info(w);
        if (!wi) continue;
        hr_init(&nvs[n]);
        hr_init(&nvc[n]);
        if (RD8(w + W_VISIBLE)) {
            HRgn s, c;
            hr_init(&s);
            hr_init(&c);
            hr_from_mac(&s, RD32(w + W_STRUC));
            hr_from_mac(&c, RD32(w + W_CONT));
            hr_op(&nvs[n], &s, &covered, HR_DIFF);
            hr_op(&nvc[n], &c, &covered, HR_DIFF);
            hr_op(&covered, &covered, &s, HR_UNION);
            hr_free(&s);
            hr_free(&c);
        }
        order[n++] = w;
    }
    HRgn screen;
    hr_init(&screen);
    hr_from_rect(&screen, mkrect(0, 0, SCREEN_H, SCREEN_W));
    hr_op(&newdesk, &screen, &covered, HR_DIFF);
    hr_free(&screen);

    /* moved window: carry its previously visible pixels along */
    HRgn carried;
    hr_init(&carried);
    if (moved) {
        WinInfo *wi = info(moved);
        int k;
        for (k = 0; k < n && order[k] != moved; k++) {}
        if (wi && k < n) {
            hr_copy(&carried, &wi->vis_cont);
            hr_offset(&carried, dh, dv);
            hr_op(&carried, &carried, &nvc[k], HR_SECT);
            if (!hr_is_empty(&carried)) {
                DrawCtx c;
                ctx_screen(&c, &carried);
                Surface s = c.s;
                Rect old = rect_offset(wm_content_global(moved), -dh, -dv);
                draw_bits_from_surface(&c, &s, old, wm_content_global(moved), 0, NULL);
                ctx_free(&c);
            }
        }
    }

    HRgn exposed;
    hr_init(&exposed);
    hr_op(&exposed, &newdesk, &desk_vis, HR_DIFF);
    paint_desk(&exposed);
    for (int k = 0; k < n; k++) {
        WinInfo *wi = info(order[k]);
        HRgn prev;
        hr_init(&prev);
        if (order[k] == moved) hr_copy(&prev, &carried);
        else hr_copy(&prev, &wi->vis_cont);
        hr_op(&exposed, &nvc[k], &prev, HR_DIFF);
        hr_free(&prev);
        if (!hr_is_empty(&exposed)) {
            DrawCtx c;
            ctx_screen(&c, &exposed);
            ctx_solid_rect(&c, mkrect(0, 0, SCREEN_H, SCREEN_W), 0xFFFFFF);
            ctx_free(&c);
            wm_invalidate_global(order[k], &exposed);
        }
        hr_copy(&wi->vis_struct, &nvs[k]);
        hr_copy(&wi->vis_cont, &nvc[k]);
        set_port_vis(order[k], &nvc[k]);
        hr_free(&nvs[k]);
        hr_free(&nvc[k]);
    }
    hr_copy(&desk_vis, &newdesk);
    hr_free(&exposed);
    hr_free(&carried);
    hr_free(&covered);
    hr_free(&newdesk);
    wm_draw_frames();
    menu_draw_bar();

    uint32_t f = wm_front();
    if (f != last_front) {
        if (last_front && info(last_front) && npending < 16) pending[npending++] = (PendingAct){last_front, 0};
        if (f && npending < 16) pending[npending++] = (PendingAct){f, 1};
        last_front = f;
    }
}

void wm_draw_frames(void) {
    for (int i = 0; i < nwins; i++) draw_frame(&wins[i]);
}

void wm_redraw_all(void) {
    if (desk_init) hr_free(&desk_vis);
    hr_init(&desk_vis);
    desk_init = 1;
    for (int i = 0; i < nwins; i++) {
        hr_free(&wins[i].vis_struct);
        hr_free(&wins[i].vis_cont);
    }
    layout(0, 0, 0);
}

void wm_menu_bar_changed(void) { menu_draw_bar(); }

void wm_invalidate_global(uint32_t w, const HRgn *global) {
    uint32_t u = RD32(w + W_UPDATE);
    HRgn cur, cont;
    hr_init(&cur);
    hr_init(&cont);
    hr_from_mac(&cur, u);
    hr_from_mac(&cont, RD32(w + W_CONT));
    HRgn add;
    hr_init(&add);
    hr_op(&add, global, &cont, HR_SECT);
    hr_op(&cur, &cur, &add, HR_UNION);
    hr_to_mac(&cur, u);
    hr_free(&cur);
    hr_free(&cont);
    hr_free(&add);
}

/* ---- list management ------------------------------------------------------------------------ */
static void unlink_window(uint32_t w) {
    uint32_t prev = 0;
    for (uint32_t x = RD32(LM_WindowList); x; prev = x, x = RD32(x + W_NEXT)) {
        if (x == w) {
            if (prev) WR32(prev + W_NEXT, RD32(w + W_NEXT));
            else WR32(LM_WindowList, RD32(w + W_NEXT));
            WR32(w + W_NEXT, 0);
            return;
        }
    }
}

static void link_window(uint32_t w, uint32_t behind) {
    if (behind == 0xFFFFFFFFu || !RD32(LM_WindowList)) {
        WR32(w + W_NEXT, RD32(LM_WindowList));
        WR32(LM_WindowList, w);
        return;
    }
    uint32_t x = RD32(LM_WindowList);
    if (behind == 0) {
        while (RD32(x + W_NEXT)) x = RD32(x + W_NEXT);
        WR32(x + W_NEXT, w);
        WR32(w + W_NEXT, 0);
        return;
    }
    WR32(w + W_NEXT, RD32(behind + W_NEXT));
    WR32(behind + W_NEXT, w);
}

static void rehilite(void) {
    uint32_t f = wm_front();
    for (uint32_t w = RD32(LM_WindowList); w; w = RD32(w + W_NEXT)) WR8(w + W_HILITED, w == f);
}

uint32_t wm_new_window(uint32_t storage, Rect bounds, const char *title, int visible, int procID,
                       uint32_t behind, int goAway, uint32_t refCon, int color) {
    int owns = 0;
    if (!storage) {
        storage = mm_new_ptr(W_SIZE + 16);
        owns = 1;
    }
    if (nwins >= MAXWIN) rt_fatal("too many windows");
    uint32_t saved = qd_port();
    port_init(storage, color);
    memset(mem + storage + PORT_SIZE, 0, W_SIZE - PORT_SIZE);
    int w = bounds.right - bounds.left, h = bounds.bottom - bounds.top;
    wr_rect(storage + PORT_RECT, mkrect(0, 0, h, w));
    Rect pb = mkrect(-bounds.top, -bounds.left, -bounds.top + SCREEN_H, -bounds.left + SCREEN_W);
    if (color) wr_rect(deref(RD32(storage + CPORT_PIXMAP)) + 6, pb);
    else wr_rect(storage + 8, pb);
    WR16(storage + PORT_TXFONT, 0);
    WR16(storage + W_KIND, 8);
    WR8(storage + W_VISIBLE, 0);
    WR8(storage + W_GOAWAY, goAway ? 0xFF : 0);
    WR32(storage + W_STRUC, rgn_new());
    WR32(storage + W_CONT, rgn_new());
    WR32(storage + W_UPDATE, rgn_new());
    WR32(storage + W_DEFPROC, (uint32_t)procID & 0xFFFF);
    uint32_t th = mm_new_handle(256);
    c_to_pstr(title ? title : "", deref(th));
    WR32(storage + W_TITLE, th);
    WR16(storage + W_TITLEW, (uint16_t)text_width(0, 12, 0, (const uint8_t *)(title ? title : ""), (int)strlen(title ? title : "")));
    WR32(storage + W_REFCON, refCon);
    rgn_set_rect(RD32(storage + W_CONT), bounds);
    calc_regions(storage);
    WinInfo *wi = &wins[nwins++];
    memset(wi, 0, sizeof *wi);
    wi->w = storage;
    wi->owns_storage = owns;
    hr_init(&wi->vis_struct);
    hr_init(&wi->vis_cont);
    wi->user_state = bounds;
    link_window(storage, behind);
    qd_set_port(storage);
    if (visible) {
        WR8(storage + W_VISIBLE, 1);
        rehilite();
        layout(0, 0, 0);
    } else {
        set_port_vis(storage, &wi->vis_cont);
    }
    (void)saved;
    return storage;
}

void wm_dispose(uint32_t w, int free_storage) {
    WinInfo *wi = info(w);
    if (!wi) return;
    ctl_dispose_all(w);
    int was_visible = RD8(w + W_VISIBLE);
    WR8(w + W_VISIBLE, 0);
    unlink_window(w);
    if (was_visible) {
        rehilite();
        layout(0, 0, 0);
    }
    if (last_front == w) last_front = 0;
    for (int i = 0; i < npending; i++)
        if (pending[i].w == w) { memmove(&pending[i], &pending[i + 1], sizeof(PendingAct) * (npending - i - 1)); npending--; i--; }
    hr_free(&wi->vis_struct);
    hr_free(&wi->vis_cont);
    int owns = wi->owns_storage;
    *wi = wins[--nwins];
    rgn_dispose(RD32(w + W_STRUC));
    rgn_dispose(RD32(w + W_CONT));
    rgn_dispose(RD32(w + W_UPDATE));
    rgn_dispose(RD32(w + PORT_VIS));
    rgn_dispose(RD32(w + PORT_CLIP));
    mm_dispose_handle(RD32(w + W_TITLE));
    if (qd_port() == w) qd_set_port(wmgr_port);
    if (free_storage && owns) mm_dispose_ptr(w);
}

void wm_show(uint32_t w, int show) {
    if (!info(w) || (RD8(w + W_VISIBLE) != 0) == (show != 0)) return;
    WR8(w + W_VISIBLE, show ? 1 : 0);
    rehilite();
    layout(0, 0, 0);
}

void wm_select(uint32_t w) {
    if (!info(w)) return;
    if (RD32(LM_WindowList) != w) {
        unlink_window(w);
        link_window(w, 0xFFFFFFFFu);
    }
    rehilite();
    layout(0, 0, 0);
}

static void move_window(uint32_t w, int h, int v, int front) {
    Rect c = wm_content_global(w);
    int dh = h - c.left, dv = v - c.top;
    if (dh || dv) {
        rgn_offset(RD32(w + W_CONT), dh, dv);
        rgn_offset(RD32(w + W_STRUC), dh, dv);
        rgn_offset(RD32(w + W_UPDATE), dh, dv);
        uint32_t bm = port_is_color(w) ? deref(RD32(w + CPORT_PIXMAP)) : w + 2;
        wr_rect(bm + 6, rect_offset(rd_rect(bm + 6), -dh, -dv));
    }
    if (front && RD32(LM_WindowList) != w) {
        unlink_window(w);
        link_window(w, 0xFFFFFFFFu);
        rehilite();
    }
    layout(w, dh, dv);
}

static void size_window(uint32_t w, int width, int height) {
    Rect c = wm_content_global(w);
    Rect n = mkrect(c.top, c.left, c.top + height, c.left + width);
    rgn_set_rect(RD32(w + W_CONT), n);
    wr_rect(w + PORT_RECT, rect_offset(mkrect(0, 0, height, width), rd_rect(w + PORT_RECT).left, rd_rect(w + PORT_RECT).top));
    calc_regions(w);
    /* resized windows are fully redrawn */
    WinInfo *wi = info(w);
    hr_free(&wi->vis_cont);
    hr_init(&wi->vis_cont);
    layout(0, 0, 0);
}

static int find_part(Point pt, uint32_t *win);

int wm_find(Point pt, uint32_t *win) {
    int part = find_part(pt, win);
    if (*win && (int16_t)RD16(*win + W_KIND) < 0 && part >= inContent) return inSysWindow;
    return part;
}

int wm_find_part(Point pt, uint32_t *win) { return find_part(pt, win); }

static int find_part(Point pt, uint32_t *win) {
    *win = 0;
    if (pt.v < MBAR_H && pt.v >= 0) return inMenuBar;
    for (uint32_t w = RD32(LM_WindowList); w; w = RD32(w + W_NEXT)) {
        if (!RD8(w + W_VISIBLE)) continue;
        if (!rgn_pt_in(RD32(w + W_STRUC), pt)) continue;
        *win = w;
        int proc = wm_proc_id(w);
        Rect ct = wm_content_global(w);
        if (pt_in_rect(pt, ct)) {
            if (has_grow(proc) && pt.h >= ct.right - 15 && pt.v >= ct.bottom - 15 && RD8(w + W_HILITED)) return inGrow;
            return inContent;
        }
        if (has_title(proc)) {
            if (RD8(w + W_HILITED) && RD8(w + W_GOAWAY) && proc != 5 && pt_in_rect(pt, close_rect(w))) return inGoAway;
            if (RD8(w + W_HILITED) && has_zoom(proc) && pt_in_rect(pt, zoom_rect(w))) {
                WinInfo *wi = info(w);
                return wi && wi->zoomed ? inZoomIn : inZoomOut;
            }
            Rect t = title_rect(w);
            if (pt_in_rect(pt, mkrect(t.top - 1, t.left - 1, t.bottom, t.right + 1))) return inDrag;
        }
        return proc == 1 || proc == 2 || proc == 3 ? inContent : inDrag;
    }
    return inDesk;
}

int wm_next_update(uint32_t *win) {
    for (uint32_t w = RD32(LM_WindowList); w; w = RD32(w + W_NEXT)) {
        if (!RD8(w + W_VISIBLE)) continue;
        if (!rgn_is_empty(RD32(w + W_UPDATE))) { *win = w; return 1; }
    }
    return 0;
}

int wm_next_activate(uint32_t *win, int *activate) {
    if (!npending) return 0;
    *win = pending[0].w;
    *activate = pending[0].activate;
    memmove(pending, pending + 1, sizeof(PendingAct) * (npending - 1));
    npending--;
    return 1;
}

/* ---- screen save/restore for menus and drag outlines ------------------------------------------ */
void wm_save_under(Rect r, uint32_t **buf) {
    r = rect_sect(r, mkrect(0, 0, SCREEN_H, SCREEN_W));
    int w = r.right - r.left, h = r.bottom - r.top;
    *buf = (uint32_t *)malloc(sizeof(uint32_t) * (w * h + 1));
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) (*buf)[y * w + x] = RD32(LAYOUT_SCREEN_BASE + ((r.top + y) * SCREEN_W + r.left + x) * 4);
}

void wm_restore_under(Rect r, uint32_t *buf) {
    r = rect_sect(r, mkrect(0, 0, SCREEN_H, SCREEN_W));
    int w = r.right - r.left, h = r.bottom - r.top;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) WR32(LAYOUT_SCREEN_BASE + ((r.top + y) * SCREEN_W + r.left + x) * 4, buf[y * w + x]);
    free(buf);
}

void wm_track_pump(void) {
    ticks_update();
    plat_pump(10);
    plat_present();
}

static void xor_outline(Rect r) {
    DrawCtx c;
    ctx_screen(&c, NULL);
    Pat gray = pat_solid_black();
    static const uint8_t g[8] = {0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55, 0xAA, 0x55};
    memcpy(gray.bits, g, 8);
    HRgn a, b;
    hr_init(&a);
    hr_init(&b);
    hr_from_rect(&a, r);
    hr_from_rect(&b, mkrect(r.top + 1, r.left + 1, r.bottom - 1, r.right - 1));
    hr_op(&a, &a, &b, HR_DIFF);
    ctx_fill(&c, &a, &gray, 10);
    hr_free(&a);
    hr_free(&b);
    ctx_free(&c);
}

/* drag a rectangle outline; returns the delta through dh and dv, 0 if released outside limit */
static int drag_outline(Rect r, Point start, Rect limit, int *dh, int *dv) {
    Point last = start;
    xor_outline(r);
    while (plat_button()) {
        wm_track_pump();
        Point m = plat_mouse();
        if (m.h != last.h || m.v != last.v) {
            xor_outline(rect_offset(r, last.h - start.h, last.v - start.v));
            last = m;
            xor_outline(rect_offset(r, last.h - start.h, last.v - start.v));
        }
    }
    xor_outline(rect_offset(r, last.h - start.h, last.v - start.v));
    *dh = last.h - start.h;
    *dv = last.v - start.v;
    return pt_in_rect(last, limit);
}

/* track a box (close/zoom) highlight */
static int track_box(uint32_t w, Rect box) {
    int in = 1, was = 0;
    DrawCtx c;
    ctx_screen(&c, NULL);
    for (;;) {
        Point m = plat_mouse();
        in = pt_in_rect(m, box);
        if (in != was) {
            ctx_invert_rect(&c, mkrect(box.top + 1, box.left + 1, box.bottom - 1, box.right - 1));
            was = in;
        }
        if (!plat_button()) break;
        wm_track_pump();
    }
    if (was) ctx_invert_rect(&c, mkrect(box.top + 1, box.left + 1, box.bottom - 1, box.right - 1));
    ctx_free(&c);
    (void)w;
    return in;
}

/* ---- traps ------------------------------------------------------------------------------------- */
static uint32_t get_wmgr_port(void) {
    if (!wmgr_port) {
        wmgr_port = sys_alloc(PORT_SIZE);
        port_init(wmgr_port, 1);
        WR32(LM_WMgrPort, wmgr_port);
    }
    return wmgr_port;
}

static void t_InitWindows(uint32_t op) {
    (void)op;
    get_wmgr_port();
    uint32_t gray = rgn_new();
    rgn_set_rect(gray, mkrect(MBAR_H, 0, SCREEN_H, SCREEN_W));
    WR32(LM_GrayRgn, gray);
    WR32(LM_WindowList, 0);
    wm_redraw_all();
    qd_set_port(wmgr_port);
}

static void t_GetWMgrPort(uint32_t op) { (void)op; WR32(pop_l(), get_wmgr_port()); }

static void new_window_common(int color) {
    uint32_t refCon = pop_l();
    int goAway = pop_bool();
    uint32_t behind = pop_l();
    int16_t proc = pop_w();
    int visible = pop_bool();
    uint32_t title = pop_l();
    Rect b = rd_rect(pop_l());
    uint32_t storage = pop_l();
    char t[256];
    pstr_to_c(title, t, sizeof t);
    ret_l(wm_new_window(storage, b, t, visible, proc, behind, goAway, refCon, color));
}
static void t_NewWindow(uint32_t op) { (void)op; new_window_common(0); }
static void t_NewCWindow(uint32_t op) { (void)op; new_window_common(1); }

static void get_new_window_common(int color) {
    uint32_t behind = pop_l(), storage = pop_l();
    int16_t id = pop_w();
    uint32_t len;
    const uint8_t *d = rsrc_raw(FOURCC('W', 'I', 'N', 'D'), id, &len);
    if (!d) { ret_l(0); return; }
    Rect b = mkrect((int16_t)((d[0] << 8) | d[1]), (int16_t)((d[2] << 8) | d[3]), (int16_t)((d[4] << 8) | d[5]), (int16_t)((d[6] << 8) | d[7]));
    int proc = (int16_t)((d[8] << 8) | d[9]);
    int vis = d[10];
    int goaway = d[12];
    uint32_t refcon = ((uint32_t)d[14] << 24) | ((uint32_t)d[15] << 16) | ((uint32_t)d[16] << 8) | d[17];
    char t[256];
    int n = d[18];
    memcpy(t, d + 19, n);
    t[n] = 0;
    ret_l(wm_new_window(storage, b, t, vis, proc, behind, goaway, refcon, color));
}
static void t_GetNewWindow(uint32_t op) { (void)op; get_new_window_common(0); }
static void t_GetNewCWindow(uint32_t op) { (void)op; get_new_window_common(1); }

static void t_CloseWindow(uint32_t op) { (void)op; wm_dispose(pop_l(), 0); }
static void t_DisposeWindow(uint32_t op) { (void)op; wm_dispose(pop_l(), 1); }
static void t_ShowWindow(uint32_t op) { (void)op; wm_show(pop_l(), 1); }
static void t_HideWindow(uint32_t op) { (void)op; wm_show(pop_l(), 0); }
static void t_ShowHide(uint32_t op) { (void)op; int s = pop_bool(); wm_show(pop_l(), s); }
static void t_SelectWindow(uint32_t op) { (void)op; wm_select(pop_l()); }
static void t_BringToFront(uint32_t op) { (void)op; wm_select(pop_l()); }
static void t_SendBehind(uint32_t op) {
    (void)op;
    uint32_t behind = pop_l(), w = pop_l();
    unlink_window(w);
    link_window(w, behind);
    rehilite();
    layout(0, 0, 0);
}
static void t_HiliteWindow(uint32_t op) {
    (void)op;
    int f = pop_bool();
    uint32_t w = pop_l();
    WR8(w + W_HILITED, f);
    WinInfo *wi = info(w);
    if (wi) draw_frame(wi);
}
static void t_FrontWindow(uint32_t op) { (void)op; ret_l(wm_front()); }
static void t_SetWTitle(uint32_t op) {
    (void)op;
    uint32_t t = pop_l(), w = pop_l();
    uint32_t th = RD32(w + W_TITLE);
    memcpy(mem + deref(th), mem + t, RD8(t) + 1);
    WinInfo *wi = info(w);
    if (wi) draw_frame(wi);
}
static void t_GetWTitle(uint32_t op) {
    (void)op;
    uint32_t t = pop_l(), w = pop_l();
    uint32_t s = deref(RD32(w + W_TITLE));
    memcpy(mem + t, mem + s, RD8(s) + 1);
}
static void t_SetWRefCon(uint32_t op) { (void)op; uint32_t v = pop_l(), w = pop_l(); WR32(w + W_REFCON, v); }
static void t_GetWRefCon(uint32_t op) { (void)op; uint32_t w = pop_l(); ret_l(RD32(w + W_REFCON)); }
static void t_SetWindowPic(uint32_t op) { (void)op; uint32_t p = pop_l(), w = pop_l(); WR32(w + W_PIC, p); }
static void t_GetWindowPic(uint32_t op) { (void)op; uint32_t w = pop_l(); ret_l(RD32(w + W_PIC)); }
static void t_MoveWindow(uint32_t op) {
    (void)op;
    int front = pop_bool();
    int16_t v = pop_w(), h = pop_w();
    move_window(pop_l(), h, v, front);
}
static void t_SizeWindow(uint32_t op) {
    (void)op;
    pop_bool();
    int16_t hgt = pop_w(), wid = pop_w();
    size_window(pop_l(), wid, hgt);
}

static void port_local_to_global_rgn(uint32_t port, HRgn *r) {
    Point o = port_origin(port);
    hr_offset(r, -o.h, -o.v);
}

static void inval(uint32_t rgnOrRect, int isRect, int valid) {
    uint32_t port = qd_port();
    if (!info(port)) return;
    HRgn r;
    hr_init(&r);
    if (isRect) hr_from_rect(&r, rd_rect(rgnOrRect));
    else hr_from_mac(&r, rgnOrRect);
    port_local_to_global_rgn(port, &r);
    if (valid) {
        uint32_t u = RD32(port + W_UPDATE);
        HRgn cur;
        hr_init(&cur);
        hr_from_mac(&cur, u);
        hr_op(&cur, &cur, &r, HR_DIFF);
        hr_to_mac(&cur, u);
        hr_free(&cur);
    } else {
        wm_invalidate_global(port, &r);
    }
    hr_free(&r);
}
static void t_InvalRect(uint32_t op) { (void)op; inval(pop_l(), 1, 0); }
static void t_InvalRgn(uint32_t op) { (void)op; inval(pop_l(), 0, 0); }
static void t_ValidRect(uint32_t op) { (void)op; inval(pop_l(), 1, 1); }
static void t_ValidRgn(uint32_t op) { (void)op; inval(pop_l(), 0, 1); }

static void t_BeginUpdate(uint32_t op) {
    (void)op;
    uint32_t w = pop_l();
    WinInfo *wi = info(w);
    if (!wi) return;
    HRgn u;
    hr_init(&u);
    hr_from_mac(&u, RD32(w + W_UPDATE));
    hr_op(&u, &u, &wi->vis_cont, HR_SECT);
    set_port_vis(w, &u);
    hr_free(&u);
    rgn_set_rect(RD32(w + W_UPDATE), mkrect(0, 0, 0, 0));
}
static void t_EndUpdate(uint32_t op) {
    (void)op;
    uint32_t w = pop_l();
    WinInfo *wi = info(w);
    if (wi) set_port_vis(w, &wi->vis_cont);
}

static void t_DrawGrowIcon(uint32_t op) {
    (void)op;
    uint32_t w = pop_l();
    if (!has_grow(wm_proc_id(w))) return;
    DrawCtx c;
    ctx_from_port(&c, w);
    Rect pr = port_rect(w);
    ctx_solid_rect(&c, mkrect(pr.top, pr.right - 16, pr.bottom, pr.right - 15), 0);
    ctx_solid_rect(&c, mkrect(pr.bottom - 16, pr.left, pr.bottom - 15, pr.right), 0);
    if (RD8(w + W_HILITED)) {
        Rect g = mkrect(pr.bottom - 15, pr.right - 15, pr.bottom, pr.right);
        ctx_solid_rect(&c, g, 0xFFFFFF);
        ctx_frame_rect(&c, mkrect(g.top + 4, g.left + 4, g.top + 13, g.left + 13), 1, 1, 0);
        ctx_frame_rect(&c, mkrect(g.top + 3, g.left + 3, g.top + 9, g.left + 9), 1, 1, 0);
    }
    ctx_free(&c);
}

static void t_FindWindow(uint32_t op) {
    (void)op;
    uint32_t wp = pop_l();
    Point pt = pt_from_l(pop_l());
    uint32_t w;
    int part = wm_find(pt, &w);
    WR32(wp, w);
    ret_w((uint16_t)part);
}

static void t_DragWindow(uint32_t op) {
    (void)op;
    Rect limit = rd_rect(pop_l());
    Point start = pt_from_l(pop_l());
    uint32_t w = pop_l();
    uint16_t mods = plat_modifiers();
    if (!(mods & modCmdKey) && RD32(LM_WindowList) != w) wm_select(w);
    int dh, dv;
    Rect s = rgn_bbox(RD32(w + W_STRUC));
    if (drag_outline(s, start, limit, &dh, &dv) && (dh || dv)) {
        Rect c = wm_content_global(w);
        move_window(w, c.left + dh, c.top + dv, 0);
    }
}

static void t_TrackGoAway(uint32_t op) {
    (void)op;
    pop_l();
    uint32_t w = pop_l();
    ret_bool(track_box(w, close_rect(w)));
}

static void t_TrackBox(uint32_t op) {
    (void)op;
    pop_w();
    pop_l();
    uint32_t w = pop_l();
    ret_bool(track_box(w, zoom_rect(w)));
}

static void t_ZoomWindow(uint32_t op) {
    (void)op;
    pop_bool();
    int16_t part = pop_w();
    uint32_t w = pop_l();
    WinInfo *wi = info(w);
    if (!wi) return;
    Rect target;
    if (part == inZoomOut) {
        wi->user_state = wm_content_global(w);
        target = mkrect(MBAR_H + 20, 3, SCREEN_H - 4, SCREEN_W - 4);
        wi->zoomed = 1;
    } else {
        target = wi->user_state;
        wi->zoomed = 0;
    }
    Rect c = wm_content_global(w);
    if (target.left != c.left || target.top != c.top) move_window(w, target.left, target.top, 0);
    size_window(w, target.right - target.left, target.bottom - target.top);
}

static void t_GrowWindow(uint32_t op) {
    (void)op;
    Rect limits = rd_rect(pop_l());
    Point start = pt_from_l(pop_l());
    uint32_t w = pop_l();
    Rect c = wm_content_global(w);
    Point last = start;
    Rect cur = c;
    xor_outline(cur);
    while (plat_button()) {
        wm_track_pump();
        Point m = plat_mouse();
        if (m.h == last.h && m.v == last.v) continue;
        last = m;
        xor_outline(cur);
        int nw = c.right - c.left + (m.h - start.h), nh = c.bottom - c.top + (m.v - start.v);
        if (nw < limits.left) nw = limits.left;
        if (nh < limits.top) nh = limits.top;
        if (nw > limits.right) nw = limits.right;
        if (nh > limits.bottom) nh = limits.bottom;
        cur = mkrect(c.top, c.left, c.top + nh, c.left + nw);
        xor_outline(cur);
    }
    xor_outline(cur);
    int nw = cur.right - cur.left, nh = cur.bottom - cur.top;
    if (nw == c.right - c.left && nh == c.bottom - c.top) ret_l(0);
    else ret_l(((uint32_t)nh << 16) | (uint32_t)nw);
}

static void t_CheckUpdate(uint32_t op) {
    (void)op;
    uint32_t ev = pop_l();
    uint32_t w;
    if (wm_next_update(&w)) {
        WR16(ev, evUpdate);
        WR32(ev + 2, w);
        ret_bool(1);
    } else {
        ret_bool(0);
    }
}

static void t_PinRect(uint32_t op) {
    (void)op;
    Point p = pt_from_l(pop_l());
    Rect r = rd_rect(pop_l());
    if (p.h < r.left) p.h = r.left;
    if (p.h >= r.right) p.h = r.right - 1;
    if (p.v < r.top) p.v = r.top;
    if (p.v >= r.bottom) p.v = r.bottom - 1;
    ret_l(pt_to_l(p));
}

static void t_DragGrayRgn(uint32_t op) {
    (void)op;
    pop_l();
    pop_w();
    uint32_t slop = pop_l();
    uint32_t limit = pop_l();
    Point start = pt_from_l(pop_l());
    uint32_t rgn = pop_l();
    (void)slop;
    int dh, dv;
    int ok = drag_outline(rgn_bbox(rgn), start, rd_rect(limit), &dh, &dv);
    ret_l(ok ? (((uint32_t)(uint16_t)dv << 16) | (uint16_t)dh) : 0x80008000u);
}

void wm_register(void) {
    TB(0xA912, t_InitWindows);
    TB(0xA910, t_GetWMgrPort);
    TB(0xAA48, t_GetWMgrPort);
    TB(0xA913, t_NewWindow);
    TB(0xAA45, t_NewCWindow);
    TB(0xA9BD, t_GetNewWindow);
    TB(0xAA46, t_GetNewCWindow);
    TB(0xA92D, t_CloseWindow);
    TB(0xA914, t_DisposeWindow);
    TB(0xA915, t_ShowWindow);
    TB(0xA916, t_HideWindow);
    TB(0xA908, t_ShowHide);
    TB(0xA91F, t_SelectWindow);
    TB(0xA920, t_BringToFront);
    TB(0xA921, t_SendBehind);
    TB(0xA91C, t_HiliteWindow);
    TB(0xA924, t_FrontWindow);
    TB(0xA91A, t_SetWTitle);
    TB(0xA919, t_GetWTitle);
    TB(0xA918, t_SetWRefCon);
    TB(0xA917, t_GetWRefCon);
    TB(0xA92E, t_SetWindowPic);
    TB(0xA92F, t_GetWindowPic);
    TB(0xA91B, t_MoveWindow);
    TB(0xA91D, t_SizeWindow);
    TB(0xA928, t_InvalRect);
    TB(0xA927, t_InvalRgn);
    TB(0xA92A, t_ValidRect);
    TB(0xA929, t_ValidRgn);
    TB(0xA922, t_BeginUpdate);
    TB(0xA923, t_EndUpdate);
    TB(0xA904, t_DrawGrowIcon);
    TB(0xA92C, t_FindWindow);
    TB(0xA925, t_DragWindow);
    TB(0xA91E, t_TrackGoAway);
    TB(0xA83B, t_TrackBox);
    TB(0xA83A, t_ZoomWindow);
    TB(0xA92B, t_GrowWindow);
    TB(0xA911, t_CheckUpdate);
    TB(0xA94E, t_PinRect);
    TB(0xA905, t_DragGrayRgn);
}

void wm_drag(uint32_t w, Point start) {
    if (RD32(LM_WindowList) != w) wm_select(w);
    int dh, dv;
    Rect s = rgn_bbox(RD32(w + W_STRUC));
    if (drag_outline(s, start, mkrect(MBAR_H, 0, SCREEN_H, SCREEN_W), &dh, &dv) && (dh || dv)) {
        Rect c = wm_content_global(w);
        move_window(w, c.left + dh, c.top + dv, 0);
    }
}

int wm_track_goaway(uint32_t w) { return track_box(w, close_rect(w)); }
