/* Host runtime shared declarations: Toolbox reimplementation for the
 * statically recompiled Mac Rogue. */
#pragma once
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu.h"

typedef void (*Func68k)(void);
typedef struct { uint32_t addr; Func68k fn; } FuncEntry;
typedef struct { int num; uint32_t base; uint32_t size; const uint8_t *data; } CodeSegment;

extern const FuncEntry rt_functions[];
extern const int rt_function_count;
extern const CodeSegment rt_segments[];
extern const int rt_segment_count;
extern const uint8_t rt_jump_table[];
extern const uint32_t rt_jump_table_offset, rt_jump_table_size;
extern const uint32_t rt_below_a5, rt_above_a5, rt_entry_point;
extern const uint8_t rt_rsrc_fork[], rt_rsrc_fork_end[];
const char *trap_name(unsigned op);

/* ---- diagnostics ------------------------------------------------------------ */
extern int rt_trace_traps;
extern int rt_lag_trace;
void rt_lag(const char *fmt, ...);
void rt_measure_input(void);
void rt_measure_draw(void);
int rt_measure_report(const char *path);
void rt_fatal(const char *fmt, ...);
void rt_log(const char *fmt, ...);
void rt_warn_once(const char *key, const char *fmt, ...);

/* ---- control ----------------------------------------------------------------- */
void call68k(uint32_t addr);
Func68k rt_lookup(uint32_t addr);

/* ---- trap registration -------------------------------------------------------- */
typedef void (*TrapFn)(uint32_t op);
void trap_register(uint32_t op, TrapFn fn);
#define TB(op, fn) trap_register(op, fn)

/* Pascal argument helpers (Toolbox traps take arguments on the 68k stack) */
static inline uint32_t pop_l(void) { return POP32(); }
static inline int16_t pop_w(void) { return (int16_t)POP16(); }
static inline uint32_t pop_uw(void) { return POP16(); }
static inline int pop_bool(void) { return (POP16() >> 8) != 0; }
static inline int pop_char(void) { return POP16() & 0xFF; }
static inline void ret_w(uint32_t v) { WR16(A(7), v); }
static inline void ret_l(uint32_t v) { WR32(A(7), v); }
static inline void ret_bool(int v) { WR16(A(7), v ? 0x0100 : 0); }

/* ---- common Mac structures ------------------------------------------------------ */
typedef struct { int16_t top, left, bottom, right; } Rect;
typedef struct { int16_t v, h; } Point;

static inline Rect rd_rect(uint32_t p) {
    Rect r = { (int16_t)RD16(p), (int16_t)RD16(p + 2), (int16_t)RD16(p + 4), (int16_t)RD16(p + 6) };
    return r;
}
static inline void wr_rect(uint32_t p, Rect r) {
    WR16(p, (uint16_t)r.top); WR16(p + 2, (uint16_t)r.left); WR16(p + 4, (uint16_t)r.bottom); WR16(p + 6, (uint16_t)r.right);
}
static inline Point pt_from_l(uint32_t l) { Point p = { (int16_t)(l >> 16), (int16_t)l }; return p; }
static inline uint32_t pt_to_l(Point p) { return ((uint32_t)(uint16_t)p.v << 16) | (uint16_t)p.h; }
static inline Point rd_pt(uint32_t a) { Point p = { (int16_t)RD16(a), (int16_t)RD16(a + 2) }; return p; }
static inline void wr_pt(uint32_t a, Point p) { WR16(a, (uint16_t)p.v); WR16(a + 2, (uint16_t)p.h); }
static inline Rect mkrect(int t, int l, int b, int r) { Rect x = { (int16_t)t, (int16_t)l, (int16_t)b, (int16_t)r }; return x; }
static inline int rect_empty(Rect r) { return r.bottom <= r.top || r.right <= r.left; }
static inline Rect rect_sect(Rect a, Rect b) {
    Rect r = { a.top > b.top ? a.top : b.top, a.left > b.left ? a.left : b.left,
               a.bottom < b.bottom ? a.bottom : b.bottom, a.right < b.right ? a.right : b.right };
    if (rect_empty(r)) r = mkrect(0, 0, 0, 0);
    return r;
}
static inline Rect rect_offset(Rect r, int dh, int dv) {
    return mkrect(r.top + dv, r.left + dh, r.bottom + dv, r.right + dh);
}
static inline int pt_in_rect(Point p, Rect r) {
    return p.h >= r.left && p.h < r.right && p.v >= r.top && p.v < r.bottom;
}

/* Pascal strings */
void pstr_to_c(uint32_t p, char *out, int max);
void c_to_pstr(const char *s, uint32_t p);
int pstr_eq_ci(uint32_t p, const char *s);

/* ---- low memory globals --------------------------------------------------------- */
#define LM_ScrVRes 0x102
#define LM_ScrHRes 0x104
#define LM_MemTop 0x108
#define LM_BufPtr 0x10C
#define LM_HeapEnd 0x114
#define LM_TheZone 0x118
#define LM_ApplLimit 0x130
#define LM_SysEvtMask 0x144
#define LM_RndSeed 0x156
#define LM_Ticks 0x16A
#define LM_KeyMap 0x174
#define LM_MBState 0x172
#define LM_Time 0x20C
#define LM_MemErr 0x220
#define LM_ROM85 0x28E
#define LM_SysZone 0x2A6
#define LM_ApplZone 0x2AA
#define LM_ROMBase 0x2AE
#define LM_Lo3Bytes 0x31A
#define LM_CPUFlag 0x12F
#define LM_ScrnBase 0x824
#define LM_MTemp 0x828
#define LM_RawMouse 0x82C
#define LM_Mouse 0x830
#define LM_CrsrRect 0x83C
#define LM_MainDevice 0x8A4
#define LM_DeviceList 0x8A8
#define LM_CurrentA5 0x904
#define LM_CurStackBase 0x908
#define LM_CurApName 0x910
#define LM_CurApRefNum 0x900
#define LM_CurMap 0xA5A
#define LM_TopMapHndl 0xA50
#define LM_SysMap 0xA58
#define LM_ResErr 0xA60
#define LM_ResLoad 0xA5E
#define LM_WindowList 0x9D6
#define LM_SaveUpdate 0x9DA
#define LM_PaintWhite 0x9DC
#define LM_WMgrPort 0x9DE
#define LM_GrayRgn 0x9EE
#define LM_CurActivate 0xA64
#define LM_CurDeactive 0xA68
#define LM_DragHook 0x9F6
#define LM_DeskPattern 0xA3C
#define LM_TheMenu 0xA26
#define LM_MenuList 0xA1C
#define LM_MBarHeight 0xBAA
#define LM_TheGDevice 0xCC8
#define LM_MMU32Bit 0xCB2
#define LM_FSFCBLen 0x3F6
#define LM_DlgFont 0xAFA
#define LM_ACount 0xA9A
#define LM_ANumber 0xA98
#define LM_DAStrings 0xAA0
#define LM_SysFontFam 0xBA6
#define LM_SysFontSize 0xBA8
#define LM_ApFontID 0x984
#define LM_CurDirStore 0x398
#define LM_SFSaveDisk 0x214
#define LM_HiliteMode 0x938
#define LM_TheCrsr 0x844
#define LM_JIODone 0x8FC
#define LM_FinderName 0x2E0

/* ---- memory manager ------------------------------------------------------------- */
enum { noErr = 0, memFullErr = -108, nilHandleErr = -109, memWZErr = -111, resNotFound = -192,
       fnfErr = -43, eofErr = -39, ioErr = -36, dupFNErr = -48, paramErr = -50, rfNumErr = -51,
       tmfoErr = -42, opWrErr = -49, permErr = -54, posErr = -40, nsvErr = -35, bdNamErr = -37,
       fBsyErr = -47, wrPermErr = -61, dirNFErr = -120, userCanceledErr = -128 };

void mm_init(void);
uint32_t mm_new_ptr(uint32_t size);
uint32_t mm_new_handle(uint32_t size);
uint32_t mm_new_handle_from(const void *data, uint32_t size);
uint32_t mm_new_empty_handle(void);
void mm_dispose_ptr(uint32_t p);
void mm_dispose_handle(uint32_t h);
uint32_t mm_ptr_size(uint32_t p);
uint32_t mm_handle_size(uint32_t h);
int mm_set_handle_size(uint32_t h, uint32_t size);
int mm_set_ptr_size(uint32_t p, uint32_t size);
uint32_t mm_recover_handle(uint32_t p);
int mm_is_handle(uint32_t h);
uint8_t mm_get_state(uint32_t h);
void mm_set_state(uint32_t h, uint8_t s);
uint32_t mm_free_bytes(void);
void mm_set_err(int e);
static inline uint32_t deref(uint32_t h) { return h ? RD32(h) : 0; }

/* runtime-owned static allocations in SYS area */
uint32_t sys_alloc(uint32_t size);

/* ---- resource manager ----------------------------------------------------------- */
void rsrc_init(void);
uint32_t rsrc_get(uint32_t type, int16_t id);
uint32_t rsrc_get_named(uint32_t type, uint32_t pname);
const uint8_t *rsrc_raw(uint32_t type, int16_t id, uint32_t *len);
int rsrc_info_by_handle(uint32_t h, uint32_t *type, int16_t *id);
void rsrc_add_system(uint32_t type, int16_t id, const uint8_t *data, uint32_t len);
#define FOURCC(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

/* ---- platform ------------------------------------------------------------------- */
/* The Mac screen covers the Windows desktop's work area (640x480 headless, or --screen WxH). */
extern int screen_w, screen_h;
extern bool screen_fixed;
#define SCREEN_W screen_w
#define SCREEN_H screen_h
/* Windows draw into their own pixels, so the screen's own pixels (for ports that are not
 * windows) need not cover the whole desktop: drawing past this is clipped. */
#define SCREEN_BUF_W 640
#define SCREEN_BUF_H 480
#define MBAR_H 20

enum { evNull = 0, evMouseDown = 1, evMouseUp = 2, evKeyDown = 3, evKeyUp = 4, evAutoKey = 5,
       evUpdate = 6, evDisk = 7, evActivate = 8, evOS = 15 };
enum { modActiveFlag = 1, modBtnState = 0x80, modCmdKey = 0x100, modShiftKey = 0x200,
       modAlphaLock = 0x400, modOptionKey = 0x800, modControlKey = 0x1000 };

/* A mouse-down from a native window names that window (win); a native close button, resize or
 * menu choice also names the window part it stands for and its answer (result). */
typedef struct {
    int what;
    uint32_t message;
    Point where;
    uint16_t modifiers;
    uint32_t win;
    int part;
    uint32_t result;
} HostEvent;

void plat_init(bool headless, int scale);
void plat_attach_console(void);
void plat_set_data_dir(const char *dir);
void plat_shutdown(void);
void plat_present(void);
void plat_maybe_present(void);
void plat_pump(int wait_ms);
uint32_t plat_ticks(void);
int plat_next_event(HostEvent *ev, int remove);
int plat_auto_key(HostEvent *ev, int remove);
void plat_post_mouse_down(Point where, uint32_t win, int part, uint32_t result);
void plat_flush_events(void);
Point plat_mouse(void);
int plat_button(void);
uint16_t plat_modifiers(void);
void plat_keymap(uint8_t out[16]);
void plat_beep(void);
const char *plat_data_dir(void);
int plat_file_dialog(int save, const char *prompt, const char *defname, char *out, int outlen);
void plat_sleep_ms(int ms);
void plat_clipboard_set(const char *mac_text, int n);
int plat_clipboard_get(char **mac_text);
void plat_screenshot(const char *path);
int trap_is_registered(uint32_t op);
extern bool plat_headless;

/* Native windows: one per Mac window, each showing that window's own pixels. Ids are 0 when
 * headless. The main window carries the menu bar and owns the others. */
int plat_win_create(uint32_t macw, int proc, int go_away, const char *title);
void plat_win_destroy(int id);
void plat_win_set_title(int id, const char *title);
/* content in Mac global coordinates; pixels is the Mac address of width x height 32-bit pixels */
void plat_win_set_frame(int id, Rect content, uint32_t pixels, int width, int height);
void plat_win_show(int id, int show, int activate);
void plat_win_activate(int id);
void plat_win_enable(int id, int enable);
void plat_win_dirty(int id);
int plat_win_read_pixel(int id, int x, int y, uint32_t *rgb);
void plat_win_set_main(int id);
/* native resize started from the Mac grow box; returns 0 if the size did not change */
int plat_win_track_grow(int id, int *width, int *height);
void plat_menu_changed(void);
/* native popup menu at global top-left where; returns the item, 0 for none, -1 when headless */
int plat_popup_menu(uint32_t menu, Rect control, int cur);

/* Window Manager callbacks for native window changes made by the user */
void wm_host_moved(uint32_t w, int h, int v);
void wm_host_activated(uint32_t w);
uint32_t wm_find_by_title(const char *title);
uint32_t wm_screen_pixel(int h, int v);
void wm_note_draw(uint32_t port);

/* Menu Manager data for the native menu bar */
typedef struct { int enabled, separator, checked, key; } MenuItemState;
int menu_bar_count(void);
uint32_t menu_bar_get(int index);
int16_t menu_get_id(uint32_t m);
void menu_get_title(uint32_t m, char *out, int max);
int menu_count_items(uint32_t m);
void menu_item_text(uint32_t m, int item, char *out, int max);
void menu_item_state(uint32_t m, int item, MenuItemState *out);

/* scripted input for headless tests */
void script_load(const char *path);
void script_tick(void);
extern bool script_exit_when_done;

/* ---- subsystems ------------------------------------------------------------------ */
void traps_register_all(void);
void rt_init(bool headless, int scale, const char *script);
void os_register(void);
void mmtraps_register(void);
void rsrc_register(void);
void qd_register(void);
void text_register(void);
void wm_register(void);
void menu_register(void);
void event_register(void);
void dialog_register(void);
void ctl_register(void);
void te_register(void);
void list_register(void);
void sound_register(void);
void file_register(void);
void sane_register(void);
void misc_register(void);

void ticks_update(void);
void sound_idle(void);
