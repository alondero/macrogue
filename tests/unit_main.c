/* Unit tests for the Toolbox runtime, linked against the full runtime and generated code. */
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
            if ((RD32(LAYOUT_SCREEN_BASE + (y * SCREEN_W + x) * 4) & 0xFFFFFF) != 0xFFFFFF) n++;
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

typedef void (*TestFn)(void);
static const struct { const char *name; TestFn fn; } tests[] = {
    {"hr_copy_of_empty_region", test_hr_copy_of_empty_region},
    {"hr_ops", test_hr_ops},
    {"nfnt_text_draws_pixels", test_nfnt_text_draws_pixels},
    {"srccopy_text_erases_cell_background", test_srccopy_text_erases_cell_background},
    {"strs_pool_is_loaded", test_strs_pool_is_loaded},
    {"modal_dialog_click_hits_button", test_modal_dialog_click_hits_button},
    {"dialog_icon_item_is_drawn", test_dialog_icon_item_is_drawn},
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
