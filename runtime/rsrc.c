/* Resource Manager over the application's embedded resource fork plus a small
 * set of host-synthesised "System file" resources. */
#include "runtime.h"

typedef struct {
    uint32_t type;
    int16_t id;
    uint8_t attrs;
    char name[64];
    const uint8_t *data;
    uint32_t len;
    uint32_t handle;
    int system;
} RsrcEntry;

static RsrcEntry *entries;
static int nentries, capentries;
static int res_load = 1;

static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }

static RsrcEntry *add_entry(void) {
    if (nentries == capentries) {
        capentries = capentries ? capentries * 2 : 512;
        entries = (RsrcEntry *)realloc(entries, sizeof(RsrcEntry) * capentries);
    }
    RsrcEntry *e = &entries[nentries++];
    memset(e, 0, sizeof *e);
    return e;
}

void rsrc_add_system(uint32_t type, int16_t id, const uint8_t *data, uint32_t len) {
    RsrcEntry *e = add_entry();
    e->type = type;
    e->id = id;
    e->data = data;
    e->len = len;
    e->system = 1;
}

void rsrc_init(void) {
    const uint8_t *f = rt_rsrc_fork;
    uint32_t data_off = be32(f), map_off = be32(f + 4);
    const uint8_t *m = f + map_off;
    uint16_t tl = be16(m + 24), nl = be16(m + 26);
    int ntypes = (int16_t)be16(m + tl) + 1;
    for (int i = 0; i < ntypes; i++) {
        const uint8_t *t = m + tl + 2 + i * 8;
        uint32_t type = be32(t);
        int count = (int16_t)be16(t + 4) + 1;
        uint16_t ref = be16(t + 6);
        for (int j = 0; j < count; j++) {
            const uint8_t *r = m + tl + ref + j * 12;
            RsrcEntry *e = add_entry();
            e->type = type;
            e->id = (int16_t)be16(r);
            int16_t name_off = (int16_t)be16(r + 2);
            e->attrs = r[4];
            uint32_t doff = ((uint32_t)r[5] << 16) | (r[6] << 8) | r[7];
            const uint8_t *d = f + data_off + doff;
            e->len = be32(d);
            e->data = d + 4;
            if (name_off != -1) {
                const uint8_t *n = m + nl + name_off;
                int len = n[0] < 63 ? n[0] : 63;
                memcpy(e->name, n + 1, len);
                e->name[len] = 0;
            }
        }
    }
}

static RsrcEntry *find(uint32_t type, int16_t id) {
    for (int i = 0; i < nentries; i++)
        if (entries[i].type == type && entries[i].id == id && !entries[i].system) return &entries[i];
    for (int i = 0; i < nentries; i++)
        if (entries[i].type == type && entries[i].id == id) return &entries[i];
    return NULL;
}

static RsrcEntry *find_handle(uint32_t h) {
    if (!h) return NULL;
    for (int i = 0; i < nentries; i++)
        if (entries[i].handle == h) return &entries[i];
    return NULL;
}

static void set_res_err(int e) { WR16(LM_ResErr, (uint16_t)e); }

static uint32_t load_entry(RsrcEntry *e) {
    if (e->handle && RD32(e->handle)) return e->handle;
    if (!e->handle) {
        e->handle = mm_new_handle_from(e->data, e->len);
        mm_set_state(e->handle, 0x20);
    } else {
        mm_set_handle_size(e->handle, e->len);
        memcpy(mem + RD32(e->handle), e->data, e->len);
    }
    return e->handle;
}

uint32_t rsrc_get(uint32_t type, int16_t id) {
    RsrcEntry *e = find(type, id);
    if (!e) { set_res_err(resNotFound); return 0; }
    set_res_err(noErr);
    if (!res_load && !e->handle) {
        e->handle = mm_new_empty_handle();
        mm_set_state(e->handle, 0x20);
        return e->handle;
    }
    return load_entry(e);
}

uint32_t rsrc_get_named(uint32_t type, uint32_t pname) {
    for (int i = 0; i < nentries; i++)
        if (entries[i].type == type && pstr_eq_ci(pname, entries[i].name)) {
            set_res_err(noErr);
            return load_entry(&entries[i]);
        }
    set_res_err(resNotFound);
    return 0;
}

const uint8_t *rsrc_raw(uint32_t type, int16_t id, uint32_t *len) {
    RsrcEntry *e = find(type, id);
    if (!e) return NULL;
    if (len) *len = e->len;
    return e->data;
}

int rsrc_info_by_handle(uint32_t h, uint32_t *type, int16_t *id) {
    RsrcEntry *e = find_handle(h);
    if (!e) return 0;
    if (type) *type = e->type;
    if (id) *id = e->id;
    return 1;
}

/* ---- traps ------------------------------------------------------------------------- */
static void t_GetResource(uint32_t op) {
    (void)op;
    int16_t id = pop_w();
    uint32_t type = pop_l();
    ret_l(rsrc_get(type, id));
}
static void t_GetNamedResource(uint32_t op) {
    (void)op;
    uint32_t name = pop_l();
    uint32_t type = pop_l();
    ret_l(rsrc_get_named(type, name));
}
static void t_ReleaseResource(uint32_t op) {
    (void)op;
    uint32_t h = pop_l();
    RsrcEntry *e = find_handle(h);
    if (!e) { set_res_err(-192); return; }
    mm_dispose_handle(h);
    e->handle = 0;
    set_res_err(noErr);
}
static void t_DetachResource(uint32_t op) {
    (void)op;
    uint32_t h = pop_l();
    RsrcEntry *e = find_handle(h);
    if (e) { e->handle = 0; mm_set_state(h, mm_get_state(h) & ~0x20); }
    set_res_err(e ? noErr : -192);
}
static void t_LoadResource(uint32_t op) {
    (void)op;
    uint32_t h = pop_l();
    RsrcEntry *e = find_handle(h);
    if (e) load_entry(e);
    set_res_err(e ? noErr : -192);
}
static void t_SizeResource(uint32_t op) {
    (void)op;
    uint32_t h = pop_l();
    RsrcEntry *e = find_handle(h);
    ret_l(e ? e->len : (uint32_t)-1);
}
static void t_ResError(uint32_t op) { (void)op; ret_w(RD16(LM_ResErr)); }
static void t_CurResFile(uint32_t op) { (void)op; ret_w(1); }
static void t_UseResFile(uint32_t op) { (void)op; pop_w(); set_res_err(0); }
static void t_SetResLoad(uint32_t op) { (void)op; res_load = pop_bool(); WR8(LM_ResLoad, res_load); }
static void t_CountResources(uint32_t op) {
    (void)op;
    uint32_t type = pop_l();
    int n = 0;
    for (int i = 0; i < nentries; i++) n += entries[i].type == type;
    ret_w(n);
}
static void t_GetIndResource(uint32_t op) {
    (void)op;
    int16_t index = pop_w();
    uint32_t type = pop_l();
    int n = 0;
    for (int i = 0; i < nentries; i++)
        if (entries[i].type == type && ++n == index) { ret_l(load_entry(&entries[i])); set_res_err(0); return; }
    set_res_err(resNotFound);
    ret_l(0);
}
static void t_HomeResFile(uint32_t op) { (void)op; pop_l(); ret_w(1); }
static void t_CloseResFile(uint32_t op) { (void)op; pop_w(); }
static void t_SetResPurge(uint32_t op) { (void)op; pop_w(); }
static void t_GetResInfo(uint32_t op) {
    (void)op;
    uint32_t name = pop_l(), ptype = pop_l(), pid = pop_l(), h = pop_l();
    RsrcEntry *e = find_handle(h);
    if (!e) { set_res_err(-192); return; }
    if (pid) WR16(pid, (uint16_t)e->id);
    if (ptype) WR32(ptype, e->type);
    if (name) c_to_pstr(e->name, name);
    set_res_err(0);
}
static void t_GetResAttrs(uint32_t op) {
    (void)op;
    uint32_t h = pop_l();
    RsrcEntry *e = find_handle(h);
    ret_w(e ? e->attrs : 0);
}

void rsrc_register(void) {
    TB(0xA9A0, t_GetResource);
    TB(0xA81F, t_GetResource);
    TB(0xA9A1, t_GetNamedResource);
    TB(0xA820, t_GetNamedResource);
    TB(0xA9A3, t_ReleaseResource);
    TB(0xA992, t_DetachResource);
    TB(0xA9A2, t_LoadResource);
    TB(0xA9A5, t_SizeResource);
    TB(0xA9AF, t_ResError);
    TB(0xA994, t_CurResFile);
    TB(0xA998, t_UseResFile);
    TB(0xA99B, t_SetResLoad);
    TB(0xA99C, t_CountResources);
    TB(0xA80D, t_CountResources);
    TB(0xA99D, t_GetIndResource);
    TB(0xA80E, t_GetIndResource);
    TB(0xA9A4, t_HomeResFile);
    TB(0xA99A, t_CloseResFile);
    TB(0xA993, t_SetResPurge);
    TB(0xA9A8, t_GetResInfo);
    TB(0xA9A6, t_GetResAttrs);
}
