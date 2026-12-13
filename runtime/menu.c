/* Menu Manager: MenuInfo handles, menu bar, pull-down tracking, key equivalents. */
#include "wm.h"

#define MAXMENUS 16
static uint32_t bar[MAXMENUS];
static int nbar;
static int16_t hilited_id;

#define ITEM_H 16
#define BAR_FONT 0

/* MenuInfo: menuID(0) menuWidth(2) menuHeight(4) menuProc(6) enableFlags(10) title(14) items... */
static uint32_t mp(uint32_t m) { return deref(m); }
static int16_t menu_id(uint32_t m) { return (int16_t)RD16(mp(m)); }

static uint32_t item_ptr(uint32_t m, int item) {
    uint32_t p = mp(m) + 14;
    p += RD8(p) + 1;
    for (int i = 1; RD8(p); i++) {
        if (i == item) return p;
        p += RD8(p) + 1 + 4;
    }
    return 0;
}

static int count_items(uint32_t m) {
    uint32_t p = mp(m) + 14;
    p += RD8(p) + 1;
    int n = 0;
    while (RD8(p)) {
        n++;
        p += RD8(p) + 1 + 4;
    }
    return n;
}

static uint32_t menu_end(uint32_t m) {
    uint32_t p = mp(m) + 14;
    p += RD8(p) + 1;
    while (RD8(p)) p += RD8(p) + 1 + 4;
    return p;
}

static int item_enabled(uint32_t m, int item) {
    uint32_t f = RD32(mp(m) + 10);
    if (!(f & 1)) return 0;
    if (item > 31) return 1;
    return (f >> item) & 1;
}

static void item_text(uint32_t m, int item, char *out, int max) {
    uint32_t p = item_ptr(m, item);
    if (!p) { out[0] = 0; return; }
    pstr_to_c(p, out, max);
}

static int is_separator(uint32_t m, int item) {
    uint32_t p = item_ptr(m, item);
    return p && RD8(p) >= 1 && RD8(p + 1) == '-';
}

static void calc_size(uint32_t m) {
    int n = count_items(m), w = 0;
    for (int i = 1; i <= n; i++) {
        char t[256];
        item_text(m, i, t, sizeof t);
        uint32_t p = item_ptr(m, i);
        int face = RD8(p + RD8(p) + 1 + 3);
        int tw = text_width(BAR_FONT, 12, face, (const uint8_t *)t, (int)strlen(t)) + 40;
        if (RD8(p + RD8(p) + 1 + 1)) tw += 50;
        if (tw > w) w = tw;
    }
    WR16(mp(m) + 2, (uint16_t)(w < 60 ? 60 : w));
    WR16(mp(m) + 4, (uint16_t)(n * ITEM_H));
}

static uint32_t new_menu(int16_t id, const char *title) {
    int tl = (int)strlen(title);
    uint32_t m = mm_new_handle(14 + 1 + tl + 1);
    uint32_t p = mp(m);
    WR16(p, (uint16_t)id);
    WR32(p + 10, 0xFFFFFFFFu);
    c_to_pstr(title, p + 14);
    WR8(p + 14 + 1 + tl, 0);
    return m;
}

static void append_item(uint32_t m, const char *text, int icon, int key, int mark, int style, int enabled) {
    uint32_t off = menu_end(m) - mp(m);
    int tl = (int)strlen(text);
    int n = count_items(m) + 1;
    mm_set_handle_size(m, off + 1 + tl + 4 + 1);
    uint32_t p = mp(m) + off;
    c_to_pstr(text, p);
    WR8(p + 1 + tl, icon);
    WR8(p + 2 + tl, key);
    WR8(p + 3 + tl, mark);
    WR8(p + 4 + tl, style);
    WR8(p + 5 + tl, 0);
    if (n <= 31) {
        uint32_t f = RD32(mp(m) + 10);
        if (enabled) f |= 1u << n;
        else f &= ~(1u << n);
        WR32(mp(m) + 10, f);
    }
}

/* AppendMenu meta-character parsing: ; separates items, ^icon !mark <style /key (disabled */
static void append_meta(uint32_t m, const char *data) {
    const char *s = data;
    while (*s) {
        char text[256];
        int tl = 0, icon = 0, key = 0, mark = 0, style = 0, enabled = 1;
        while (*s && *s != ';' && *s != '\r') {
            char c = *s++;
            if (c == '^' && *s) icon = *s++;
            else if (c == '!' && *s) mark = (uint8_t)*s++;
            else if (c == '<' && *s) {
                char st = *s++;
                style |= st == 'B' ? 1 : st == 'I' ? 2 : st == 'U' ? 4 : st == 'O' ? 8 : st == 'S' ? 16 : 0;
            } else if (c == '/' && *s) key = (uint8_t)*s++;
            else if (c == '(') enabled = 0;
            else if (tl < 255) text[tl++] = c;
        }
        text[tl] = 0;
        if (tl && text[0] == '-') enabled = 0;
        append_item(m, text, icon, key, mark, style, enabled);
        if (*s) s++;
    }
    calc_size(m);
}

/* ---- drawing ------------------------------------------------------------------------- */
static const char *apple_title = "\x14";

static int title_width(uint32_t m) {
    char t[256];
    pstr_to_c(mp(m) + 14, t, sizeof t);
    if (!strcmp(t, apple_title)) return 30;
    return text_width(BAR_FONT, 12, 0, (const uint8_t *)t, (int)strlen(t)) + 20;
}

static int title_left(int idx) {
    int x = 10;
    for (int i = 0; i < idx; i++) x += title_width(bar[i]);
    return x;
}

static void draw_apple(DrawCtx *c, int x, int y, uint32_t rgb) {
    static const char *apple[12] = {
        "      ## ", "     ##  ", "  ### ###", " ########", "######## ", "######## ",
        "######## ", "#########", " ########", " ########", "  ###### ", "   ## ## "};
    for (int r = 0; r < 12; r++)
        for (int k = 0; apple[r][k]; k++)
            if (apple[r][k] == '#') ctx_solid_rect(c, mkrect(y + r, x + k, y + r + 1, x + k + 1), rgb);
}

static void draw_title(DrawCtx *c, int idx, int hil) {
    uint32_t m = bar[idx];
    int x = title_left(idx), w = title_width(m);
    Rect r = mkrect(0, x, MBAR_H - 1, x + w);
    ctx_solid_rect(c, r, hil ? 0 : 0xFFFFFF);
    uint32_t col = hil ? 0xFFFFFF : (item_enabled(m, 0) ? 0 : 0x888888);
    char t[256];
    pstr_to_c(mp(m) + 14, t, sizeof t);
    if (!strcmp(t, apple_title)) draw_apple(c, x + 10, 4, col);
    else {
        uint32_t fg = c->fg;
        c->fg = col;
        ctx_draw_text(c, x + 10, 14, (const uint8_t *)t, (int)strlen(t), BAR_FONT, 12, 0, 1);
        c->fg = fg;
    }
}

void menu_draw_bar(void) {
    DrawCtx c;
    ctx_screen(&c, NULL);
    ctx_solid_rect(&c, mkrect(0, 0, MBAR_H - 1, SCREEN_W), 0xFFFFFF);
    ctx_solid_rect(&c, mkrect(MBAR_H - 1, 0, MBAR_H, SCREEN_W), 0);
    for (int i = 0; i < nbar; i++) draw_title(&c, i, menu_id(bar[i]) == hilited_id);
    ctx_free(&c);
}

static Rect menu_rect(int idx) {
    uint32_t m = bar[idx];
    calc_size(m);
    int x = title_left(idx);
    int w = (int16_t)RD16(mp(m) + 2), h = (int16_t)RD16(mp(m) + 4);
    if (x + w + 2 > SCREEN_W) x = SCREEN_W - w - 2;
    return mkrect(MBAR_H - 1, x, MBAR_H - 1 + h + 2, x + w + 2);
}

static void draw_item(DrawCtx *c, uint32_t m, Rect mr, int i, int hil) {
    Rect ir = mkrect(mr.top + 1 + (i - 1) * ITEM_H, mr.left + 1, mr.top + 1 + i * ITEM_H, mr.right - 1);
    ctx_solid_rect(c, ir, hil ? 0 : 0xFFFFFF);
    if (is_separator(m, i)) {
        for (int x = ir.left; x < ir.right; x += 2) ctx_solid_rect(c, mkrect(ir.top + 8, x, ir.top + 9, x + 1), 0x888888);
        return;
    }
    uint32_t p = item_ptr(m, i);
    int tl = RD8(p);
    int key = RD8(p + tl + 2), mark = RD8(p + tl + 3), face = RD8(p + tl + 4);
    uint32_t col = hil ? 0xFFFFFF : item_enabled(m, i) ? 0 : 0x888888;
    uint32_t fg = c->fg;
    c->fg = col;
    char t[256];
    item_text(m, i, t, sizeof t);
    ctx_draw_text(c, ir.left + 14, ir.top + 12, (const uint8_t *)t, (int)strlen(t), BAR_FONT, 12, face, 1);
    if (mark) {
        uint8_t mk = mark == 0x12 ? 0xC3 : (uint8_t)mark;
        ctx_draw_text(c, ir.left + 2, ir.top + 12, &mk, 1, BAR_FONT, 12, 0, 1);
    }
    if (key) {
        char ks[16];
        snprintf(ks, sizeof ks, "Ctrl+%c", key >= 'a' && key <= 'z' ? key - 32 : key);
        int kw = text_width(BAR_FONT, 12, 0, (const uint8_t *)ks, (int)strlen(ks));
        ctx_draw_text(c, ir.right - kw - 8, ir.top + 12, (const uint8_t *)ks, (int)strlen(ks), BAR_FONT, 12, 0, 1);
    }
    c->fg = fg;
}

static void draw_menu(DrawCtx *c, int idx, Rect mr) {
    uint32_t m = bar[idx];
    Rect box = mkrect(mr.top, mr.left, mr.bottom - 1, mr.right - 1);
    ctx_solid_rect(c, box, 0xFFFFFF);
    ctx_frame_rect(c, box, 1, 1, 0);
    ctx_solid_rect(c, mkrect(box.bottom, box.left + 2, mr.bottom, mr.right), 0);
    ctx_solid_rect(c, mkrect(box.top + 2, box.right, mr.bottom, mr.right), 0);
    int n = count_items(m);
    for (int i = 1; i <= n; i++) draw_item(c, m, box, i, 0);
}

static int find_bar_index(int16_t id) {
    for (int i = 0; i < nbar; i++)
        if (menu_id(bar[i]) == id) return i;
    return -1;
}

/* ---- tracking ------------------------------------------------------------------------------ */
static uint32_t menu_select(Point start) {
    (void)start;
    DrawCtx c;
    ctx_screen(&c, NULL);
    int open = -1, item = 0;
    Rect open_r = {0, 0, 0, 0};
    uint32_t *saved = NULL;
    for (;;) {
        Point m = plat_mouse();
        int over = -1;
        if (m.v >= 0 && m.v < MBAR_H)
            for (int i = 0; i < nbar; i++) {
                int x = title_left(i), w = title_width(bar[i]);
                if (m.h >= x && m.h < x + w) over = i;
            }
        if (over >= 0 && over != open) {
            if (open >= 0) {
                wm_restore_under(open_r, saved);
                draw_title(&c, open, 0);
            }
            open = over;
            item = 0;
            draw_title(&c, open, 1);
            open_r = menu_rect(open);
            wm_save_under(open_r, &saved);
            if (item_enabled(bar[open], 0)) draw_menu(&c, open, open_r);
        }
        int new_item = 0;
        if (open >= 0 && item_enabled(bar[open], 0) && pt_in_rect(m, mkrect(open_r.top + 1, open_r.left, open_r.bottom - 2, open_r.right - 1))) {
            new_item = (m.v - open_r.top - 1) / ITEM_H + 1;
            if (new_item > count_items(bar[open]) || !item_enabled(bar[open], new_item) || is_separator(bar[open], new_item)) new_item = 0;
        }
        if (new_item != item) {
            Rect box = mkrect(open_r.top, open_r.left, open_r.bottom - 1, open_r.right - 1);
            if (item) draw_item(&c, bar[open], box, item, 0);
            item = new_item;
            if (item) draw_item(&c, bar[open], box, item, 1);
        }
        if (!plat_button()) break;
        wm_track_pump();
    }
    uint32_t result = 0;
    if (open >= 0) {
        if (item) {
            Rect box = mkrect(open_r.top, open_r.left, open_r.bottom - 1, open_r.right - 1);
            for (int k = 0; k < 2; k++) {
                draw_item(&c, bar[open], box, item, 0);
                plat_present();
                plat_sleep_ms(40);
                draw_item(&c, bar[open], box, item, 1);
                plat_present();
                plat_sleep_ms(40);
            }
            result = ((uint32_t)(uint16_t)menu_id(bar[open]) << 16) | (uint32_t)item;
            hilited_id = menu_id(bar[open]);
        } else {
            draw_title(&c, open, 0);
        }
        wm_restore_under(open_r, saved);
    }
    ctx_free(&c);
    return result;
}

static uint32_t menu_key(int ch) {
    if (ch >= 'A' && ch <= 'Z') ch += 32;
    for (int i = 0; i < nbar; i++) {
        uint32_t m = bar[i];
        int n = count_items(m);
        for (int k = 1; k <= n; k++) {
            uint32_t p = item_ptr(m, k);
            int key = RD8(p + RD8(p) + 2);
            if (key >= 'A' && key <= 'Z') key += 32;
            if (key && key == ch && item_enabled(m, k)) {
                hilited_id = menu_id(m);
                menu_draw_bar();
                return ((uint32_t)(uint16_t)menu_id(m) << 16) | (uint32_t)k;
            }
        }
    }
    return 0;
}

/* ---- traps ------------------------------------------------------------------------------------ */
static void t_InitMenus(uint32_t op) { (void)op; nbar = 0; hilited_id = 0; menu_draw_bar(); }
static void t_GetMenu(uint32_t op) {
    (void)op;
    int16_t id = pop_w();
    uint32_t len;
    const uint8_t *d = rsrc_raw(FOURCC('M', 'E', 'N', 'U'), id, &len);
    if (!d) { ret_l(0); return; }
    uint32_t m = mm_new_handle_from(d, len);
    calc_size(m);
    ret_l(m);
}
static void t_NewMenu(uint32_t op) {
    (void)op;
    uint32_t t = pop_l();
    int16_t id = pop_w();
    char title[256];
    pstr_to_c(t, title, sizeof title);
    ret_l(new_menu(id, title));
}
static void t_AppendMenu(uint32_t op) {
    (void)op;
    uint32_t d = pop_l(), m = pop_l();
    char s[256];
    pstr_to_c(d, s, sizeof s);
    append_meta(m, s);
}
static void t_InsertMenuItem(uint32_t op) {
    (void)op;
    int16_t after = pop_w();
    uint32_t d = pop_l(), m = pop_l();
    char s[256];
    pstr_to_c(d, s, sizeof s);
    /* insert by rebuilding: append to a temp menu then splice */
    int n = count_items(m);
    if (after >= n) { append_meta(m, s); return; }
    uint32_t tmp = new_menu(0, "");
    append_meta(tmp, s);
    uint32_t ins_at = item_ptr(m, after + 1) - mp(m);
    uint32_t tstart = mp(tmp) + 14 + 1 + RD8(mp(tmp) + 14);
    uint32_t tlen = menu_end(tmp) - tstart;
    uint32_t old = mm_handle_size(m);
    mm_set_handle_size(m, old + tlen);
    uint8_t *b = mem + mp(m);
    memmove(b + ins_at + tlen, b + ins_at, old - ins_at);
    memcpy(b + ins_at, mem + mp(tmp) + 14 + 1 + RD8(mp(tmp) + 14), tlen);
    uint32_t f = RD32(mp(m) + 10);
    int added = count_items(tmp);
    uint32_t low = f & ((2u << after) - 1);
    uint32_t high = (f & ~((2u << after) - 1)) << added;
    WR32(mp(m) + 10, low | high | (((1u << added) - 1) << (after + 1)));
    mm_dispose_handle(tmp);
    calc_size(m);
}
static void t_DeleteMenuItem(uint32_t op) {
    (void)op;
    int16_t item = pop_w();
    uint32_t m = pop_l();
    uint32_t p = item_ptr(m, item);
    if (!p) return;
    uint32_t len = RD8(p) + 5, off = p - mp(m), size = mm_handle_size(m);
    memmove(mem + p, mem + p + len, size - off - len);
    mm_set_handle_size(m, size - len);
    uint32_t f = RD32(mp(m) + 10);
    uint32_t low = f & ((1u << item) - 1);
    WR32(mp(m) + 10, low | ((f >> 1) & ~((1u << item) - 1)));
    calc_size(m);
}
static void t_AppendResMenu(uint32_t op) { (void)op; pop_l(); pop_l(); }
static void t_InsertMenu(uint32_t op) {
    (void)op;
    int16_t before = pop_w();
    uint32_t m = pop_l();
    if (find_bar_index(menu_id(m)) >= 0 || nbar >= MAXMENUS) return;
    int at = nbar;
    if (before) {
        int i = find_bar_index(before);
        if (i >= 0) at = i;
    }
    memmove(&bar[at + 1], &bar[at], sizeof(uint32_t) * (nbar - at));
    bar[at] = m;
    nbar++;
}
static void t_DeleteMenu(uint32_t op) {
    (void)op;
    int16_t id = pop_w();
    int i = find_bar_index(id);
    if (i < 0) return;
    memmove(&bar[i], &bar[i + 1], sizeof(uint32_t) * (nbar - i - 1));
    nbar--;
}
static void t_ClearMenuBar(uint32_t op) { (void)op; nbar = 0; }
static void t_DrawMenuBar(uint32_t op) { (void)op; menu_draw_bar(); }
static void t_HiliteMenu(uint32_t op) { (void)op; hilited_id = pop_w(); menu_draw_bar(); }
static void t_FlashMenuBar(uint32_t op) { (void)op; pop_w(); }
static void t_DisposeMenu(uint32_t op) { (void)op; mm_dispose_handle(pop_l()); }
static void t_CalcMenuSize(uint32_t op) { (void)op; calc_size(pop_l()); }
static void t_GetMenuHandle(uint32_t op) {
    (void)op;
    int16_t id = pop_w();
    int i = find_bar_index(id);
    ret_l(i >= 0 ? bar[i] : 0);
}
static void set_enable(uint32_t m, int item, int on) {
    uint32_t f = RD32(mp(m) + 10);
    if (item > 31) return;
    if (on) f |= 1u << item;
    else f &= ~(1u << item);
    WR32(mp(m) + 10, f);
}
static void t_EnableItem(uint32_t op) { (void)op; int16_t i = pop_w(); uint32_t m = pop_l(); set_enable(m, i, 1); if (!i) menu_draw_bar(); }
static void t_DisableItem(uint32_t op) { (void)op; int16_t i = pop_w(); uint32_t m = pop_l(); set_enable(m, i, 0); if (!i) menu_draw_bar(); }
static void t_CheckItem(uint32_t op) {
    (void)op;
    int on = pop_bool();
    int16_t i = pop_w();
    uint32_t p = item_ptr(pop_l(), i);
    if (p) WR8(p + RD8(p) + 3, on ? 0x12 : 0);
}
static void t_SetItemMark(uint32_t op) {
    (void)op;
    int mk = pop_char();
    int16_t i = pop_w();
    uint32_t p = item_ptr(pop_l(), i);
    if (p) WR8(p + RD8(p) + 3, mk);
}
static void t_GetItemMark(uint32_t op) {
    (void)op;
    uint32_t out = pop_l();
    int16_t i = pop_w();
    uint32_t p = item_ptr(pop_l(), i);
    WR16(out, p ? RD8(p + RD8(p) + 3) : 0);
}
static void t_SetItemStyle(uint32_t op) {
    (void)op;
    int st = POP16() & 0xFF;
    int16_t i = pop_w();
    uint32_t p = item_ptr(pop_l(), i);
    if (p) WR8(p + RD8(p) + 4, st);
}
static void t_GetMenuItemText(uint32_t op) {
    (void)op;
    uint32_t out = pop_l();
    int16_t i = pop_w();
    uint32_t p = item_ptr(pop_l(), i);
    if (p) memcpy(mem + out, mem + p, RD8(p) + 1);
    else WR8(out, 0);
}
static void t_SetMenuItemText(uint32_t op) {
    (void)op;
    uint32_t s = pop_l();
    int16_t i = pop_w();
    uint32_t m = pop_l();
    uint32_t p = item_ptr(m, i);
    if (!p) return;
    int oldlen = RD8(p), newlen = RD8(s);
    uint32_t off = p - mp(m), size = mm_handle_size(m);
    uint8_t tail[4];
    memcpy(tail, mem + p + 1 + oldlen, 4);
    if (newlen > oldlen) mm_set_handle_size(m, size + newlen - oldlen);
    uint8_t *b = mem + mp(m);
    memmove(b + off + 1 + newlen + 4, b + off + 1 + oldlen + 4, size - off - 1 - oldlen - 4);
    if (newlen < oldlen) mm_set_handle_size(m, size + newlen - oldlen);
    b = mem + mp(m);
    memcpy(b + off, mem + s, newlen + 1);
    memcpy(b + off + 1 + newlen, tail, 4);
    calc_size(m);
}
static void t_CountMItems(uint32_t op) { (void)op; ret_w((uint16_t)count_items(pop_l())); }
static void t_MenuSelect(uint32_t op) { (void)op; Point p = pt_from_l(pop_l()); ret_l(menu_select(p)); }
static void t_MenuKey(uint32_t op) { (void)op; int ch = pop_char(); ret_l(menu_key(ch)); }
static void t_SetMenuBar(uint32_t op) { (void)op; pop_l(); }
static void t_GetMenuBar(uint32_t op) { (void)op; ret_l(mm_new_handle(4)); }

void menu_register(void) {
    TB(0xA930, t_InitMenus);
    TB(0xA9BF, t_GetMenu);
    TB(0xA931, t_NewMenu);
    TB(0xA933, t_AppendMenu);
    TB(0xA826, t_InsertMenuItem);
    TB(0xA952, t_DeleteMenuItem);
    TB(0xA94D, t_AppendResMenu);
    TB(0xA951, t_AppendResMenu);
    TB(0xA935, t_InsertMenu);
    TB(0xA936, t_DeleteMenu);
    TB(0xA934, t_ClearMenuBar);
    TB(0xA937, t_DrawMenuBar);
    TB(0xA938, t_HiliteMenu);
    TB(0xA94C, t_FlashMenuBar);
    TB(0xA932, t_DisposeMenu);
    TB(0xA948, t_CalcMenuSize);
    TB(0xA949, t_GetMenuHandle);
    TB(0xA939, t_EnableItem);
    TB(0xA93A, t_DisableItem);
    TB(0xA945, t_CheckItem);
    TB(0xA944, t_SetItemMark);
    TB(0xA943, t_GetItemMark);
    TB(0xA942, t_SetItemStyle);
    TB(0xA946, t_GetMenuItemText);
    TB(0xA947, t_SetMenuItemText);
    TB(0xA950, t_CountMItems);
    TB(0xA93D, t_MenuSelect);
    TB(0xA93E, t_MenuKey);
    TB(0xA93C, t_SetMenuBar);
    TB(0xA93B, t_GetMenuBar);
}

/* ---- popup menus ------------------------------------------------------------------------------ */
static struct { int16_t id; uint32_t h; } loaded[16];
static int nloaded;

uint32_t menu_load(int16_t id) {
    for (int i = 0; i < nloaded; i++)
        if (loaded[i].id == id) return loaded[i].h;
    uint32_t len;
    const uint8_t *d = rsrc_raw(FOURCC('M', 'E', 'N', 'U'), id, &len);
    if (!d) return 0;
    uint32_t m = mm_new_handle_from(d, len);
    calc_size(m);
    if (nloaded < 16) loaded[nloaded++] = (typeof(loaded[0])){id, m};
    return m;
}

int menu_count_items(uint32_t m) { return count_items(m); }
void menu_item_text(uint32_t m, int item, char *out, int max) { item_text(m, item, out, max); }

int menu_popup_select(uint32_t m, int left, int top, int cur) {
    calc_size(m);
    int n = count_items(m);
    int w = (int16_t)RD16(mp(m) + 2), h = n * ITEM_H;
    if (cur < 1) cur = 1;
    int y = top - (cur - 1) * ITEM_H - 1;
    if (y < MBAR_H) y = MBAR_H;
    if (y + h + 3 > SCREEN_H) y = SCREEN_H - h - 3;
    Rect mr = mkrect(y, left, y + h + 3, left + w + 3);
    Rect box = mkrect(mr.top, mr.left, mr.bottom - 1, mr.right - 1);
    uint32_t *saved;
    wm_save_under(mr, &saved);
    DrawCtx c;
    ctx_screen(&c, NULL);
    ctx_solid_rect(&c, box, 0xFFFFFF);
    ctx_frame_rect(&c, box, 1, 1, 0);
    ctx_solid_rect(&c, mkrect(box.bottom, box.left + 2, mr.bottom, mr.right), 0);
    ctx_solid_rect(&c, mkrect(box.top + 2, box.right, mr.bottom, mr.right), 0);
    for (int i = 1; i <= n; i++) draw_item(&c, m, box, i, 0);
    int item = 0;
    for (;;) {
        Point p = plat_mouse();
        int ni = 0;
        if (pt_in_rect(p, mkrect(box.top + 1, box.left, box.bottom - 1, box.right))) {
            ni = (p.v - box.top - 1) / ITEM_H + 1;
            if (ni > n || !item_enabled(m, ni) || is_separator(m, ni)) ni = 0;
        }
        if (ni != item) {
            if (item) draw_item(&c, m, box, item, 0);
            item = ni;
            if (item) draw_item(&c, m, box, item, 1);
        }
        if (!plat_button()) break;
        wm_track_pump();
    }
    ctx_free(&c);
    wm_restore_under(mr, saved);
    return item;
}
