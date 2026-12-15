/* File Manager (data forks only) and Standard File, backed by host directories.
 * Volume reference 0/-1 is the MacRogueData folder; Standard File registers any other
 * folder the user picks as a working-directory reference number. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "runtime.h"

#define IO_RESULT 16
#define IO_NAMEPTR 18
#define IO_VREFNUM 22
#define IO_REFNUM 24
#define IO_PERMSSN 27
#define IO_MISC 28
#define IO_BUFFER 32
#define IO_REQCOUNT 36
#define IO_ACTCOUNT 40
#define IO_POSMODE 44
#define IO_POSOFFSET 46
#define IO_FDIRINDEX 28
#define IO_FLATTRIB 30
#define IO_FLFNDRINFO 32
#define IO_FLNUM 48
#define IO_FLLGLEN 54
#define IO_FLPYLEN 58
#define IO_FLRLGLEN 64
#define IO_FLRPYLEN 68
#define IO_FLCRDAT 72
#define IO_FLMDDAT 76

#define MAXDIRS 16
static char dirs[MAXDIRS][MAX_PATH];
static int ndirs;

#define MAXFILES 32
typedef struct { HANDLE h; int used; } HostFile;
static HostFile files[MAXFILES];
#define REF_BASE 10

static const char *dir_for(int16_t vref) {
    if (vref <= -100 && vref > -100 - ndirs) return dirs[-100 - vref];
    return plat_data_dir();
}

static int16_t vref_for_dir(const char *dir) {
    if (!_stricmp(dir, plat_data_dir())) return -1;
    for (int i = 0; i < ndirs; i++)
        if (!_stricmp(dirs[i], dir)) return (int16_t)(-100 - i);
    if (ndirs >= MAXDIRS) return -1;
    snprintf(dirs[ndirs], MAX_PATH, "%s", dir);
    return (int16_t)(-100 - ndirs++);
}

/* Mac file name (possibly a "Volume:Folder:name" path) to a host path. */
static void host_path(int16_t vref, uint32_t pname, char *out, int max) {
    char name[256];
    pstr_to_c(pname, name, sizeof name);
    const char *base = strrchr(name, ':');
    base = base ? base + 1 : name;
    char clean[256];
    int n = 0;
    for (const char *s = base; *s && n < 255; s++) clean[n++] = strchr("/\\*?\"<>|", *s) ? '_' : *s;
    clean[n] = 0;
    snprintf(out, max, "%s\\%s", dir_for(vref), clean);
}

static int16_t err_from_win(void) {
    DWORD e = GetLastError();
    switch (e) {
    case ERROR_FILE_NOT_FOUND: return fnfErr;
    case ERROR_PATH_NOT_FOUND: return dirNFErr;
    case ERROR_ACCESS_DENIED: return permErr;
    case ERROR_SHARING_VIOLATION: return fBsyErr;
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS: return dupFNErr;
    case ERROR_DISK_FULL: return -34;
    default: return ioErr;
    }
}

static void result(uint32_t pb, int16_t err) {
    WR16(pb + IO_RESULT, (uint16_t)err);
    D(0) = (uint32_t)(int32_t)err;
}

static HostFile *file_of(int16_t ref) {
    int i = ref - REF_BASE;
    if (i < 0 || i >= MAXFILES || !files[i].used) return NULL;
    return &files[i];
}

/* Finder type/creator are kept in an NTFS alternate data stream next to the data. */
static void get_finder_info(const char *path, uint8_t info[8]) {
    char ads[MAX_PATH + 32];
    snprintf(ads, sizeof ads, "%s:MacFinderInfo", path);
    memcpy(info, "TEXT????", 8);
    HANDLE h = CreateFileA(ads, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD got = 0;
    uint8_t buf[8];
    if (ReadFile(h, buf, 8, &got, NULL) && got == 8) memcpy(info, buf, 8);
    CloseHandle(h);
}

static void set_finder_info(const char *path, const uint8_t info[8]) {
    char ads[MAX_PATH + 32];
    snprintf(ads, sizeof ads, "%s:MacFinderInfo", path);
    HANDLE h = CreateFileA(ads, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD put;
    WriteFile(h, info, 8, &put, NULL);
    CloseHandle(h);
}

static uint32_t mac_time(const FILETIME *ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft->dwLowDateTime;
    u.HighPart = ft->dwHighDateTime;
    /* 1601 -> 1904 is 9561628800 seconds */
    return (uint32_t)(u.QuadPart / 10000000ULL - 9561628800ULL);
}

static void open_common(uint32_t pb, int16_t vref, uint32_t name) {
    char path[MAX_PATH];
    host_path(vref, name, path, sizeof path);
    int perm = RD8(pb + IO_PERMSSN);
    DWORD access = perm == 1 ? GENERIC_READ : perm == 2 ? GENERIC_WRITE : GENERIC_READ | GENERIC_WRITE;
    HANDLE h = CreateFileA(path, access, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE && perm == 0) h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        WR16(pb + IO_REFNUM, 0);
        result(pb, err_from_win());
        return;
    }
    for (int i = 0; i < MAXFILES; i++)
        if (!files[i].used) {
            files[i].used = 1;
            files[i].h = h;
            WR16(pb + IO_REFNUM, (uint16_t)(REF_BASE + i));
            result(pb, noErr);
            return;
        }
    CloseHandle(h);
    result(pb, tmfoErr);
}

static void t_Open(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    open_common(pb, (int16_t)RD16(pb + IO_VREFNUM), RD32(pb + IO_NAMEPTR));
}

static void t_Close(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    HostFile *f = file_of((int16_t)RD16(pb + IO_REFNUM));
    if (!f) { result(pb, rfNumErr); return; }
    CloseHandle(f->h);
    f->used = 0;
    result(pb, noErr);
}

static void seek(HostFile *f, uint32_t pb) {
    int mode = RD16(pb + IO_POSMODE) & 3;
    int32_t off = (int32_t)RD32(pb + IO_POSOFFSET);
    DWORD how = mode == 1 ? FILE_BEGIN : mode == 2 ? FILE_END : FILE_CURRENT;
    if (mode == 0) off = 0;
    SetFilePointer(f->h, off, NULL, how);
}

static void t_Read(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    HostFile *f = file_of((int16_t)RD16(pb + IO_REFNUM));
    if (!f) { result(pb, rfNumErr); return; }
    seek(f, pb);
    uint32_t want = RD32(pb + IO_REQCOUNT), buf = RD32(pb + IO_BUFFER) & ADDR_MASK;
    uint16_t mode = (uint16_t)RD16(pb + IO_POSMODE);
    DWORD got = 0;
    if (mode & 0x80) {
        uint8_t nl = (uint8_t)(mode >> 8);
        while (got < want) {
            DWORD one = 0;
            if (!ReadFile(f->h, mem + buf + got, 1, &one, NULL) || !one) break;
            got++;
            if (mem[buf + got - 1] == nl) break;
        }
    } else {
        ReadFile(f->h, mem + buf, want, &got, NULL);
    }
    WR32(pb + IO_ACTCOUNT, got);
    WR32(pb + IO_POSOFFSET, SetFilePointer(f->h, 0, NULL, FILE_CURRENT));
    int hit_nl = (mode & 0x80) && got > 0 && mem[buf + got - 1] == (uint8_t)(mode >> 8);
    result(pb, got < want && !hit_nl ? eofErr : noErr);
}

static void t_Write(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    HostFile *f = file_of((int16_t)RD16(pb + IO_REFNUM));
    if (!f) { result(pb, rfNumErr); return; }
    seek(f, pb);
    uint32_t want = RD32(pb + IO_REQCOUNT), buf = RD32(pb + IO_BUFFER) & ADDR_MASK;
    DWORD put = 0;
    BOOL ok = WriteFile(f->h, mem + buf, want, &put, NULL);
    WR32(pb + IO_ACTCOUNT, put);
    WR32(pb + IO_POSOFFSET, SetFilePointer(f->h, 0, NULL, FILE_CURRENT));
    result(pb, ok ? noErr : (int16_t)wrPermErr);
}

static void t_Create(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    char path[MAX_PATH];
    host_path((int16_t)RD16(pb + IO_VREFNUM), RD32(pb + IO_NAMEPTR), path, sizeof path);
    HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_NEW, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) { result(pb, err_from_win()); return; }
    CloseHandle(h);
    result(pb, noErr);
}

static void t_Delete(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    char path[MAX_PATH];
    host_path((int16_t)RD16(pb + IO_VREFNUM), RD32(pb + IO_NAMEPTR), path, sizeof path);
    result(pb, DeleteFileA(path) ? noErr : err_from_win());
}

static void fill_info(uint32_t pb, const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path, GetFileExInfoStandard, &a)) { result(pb, err_from_win()); return; }
    uint8_t info[8];
    get_finder_info(path, info);
    WR8(pb + IO_FLATTRIB, 0);
    for (int i = 0; i < 16; i++) WR8(pb + IO_FLFNDRINFO + i, 0);
    for (int i = 0; i < 8; i++) WR8(pb + IO_FLFNDRINFO + i, info[i]);
    WR32(pb + IO_FLLGLEN, a.nFileSizeLow);
    WR32(pb + IO_FLPYLEN, (a.nFileSizeLow + 511) & ~511u);
    WR32(pb + IO_FLRLGLEN, 0);
    WR32(pb + IO_FLRPYLEN, 0);
    WR32(pb + IO_FLCRDAT, mac_time(&a.ftCreationTime));
    WR32(pb + IO_FLMDDAT, mac_time(&a.ftLastWriteTime));
    result(pb, noErr);
}

static void t_GetFileInfo(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    int16_t vref = (int16_t)RD16(pb + IO_VREFNUM);
    int16_t index = (int16_t)RD16(pb + IO_FDIRINDEX);
    char path[MAX_PATH];
    if (index > 0) {
        char pattern[MAX_PATH];
        snprintf(pattern, sizeof pattern, "%s\\*", dir_for(vref));
        WIN32_FIND_DATAA fd;
        HANDLE fh = FindFirstFileA(pattern, &fd);
        int k = 0, found = 0;
        if (fh != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                if (++k == index) { found = 1; break; }
            } while (FindNextFileA(fh, &fd));
            FindClose(fh);
        }
        if (!found) { result(pb, fnfErr); return; }
        uint32_t np = RD32(pb + IO_NAMEPTR);
        if (np) c_to_pstr(fd.cFileName, np);
        snprintf(path, sizeof path, "%s\\%s", dir_for(vref), fd.cFileName);
    } else {
        host_path(vref, RD32(pb + IO_NAMEPTR), path, sizeof path);
    }
    fill_info(pb, path);
}

static void t_SetFileInfo(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    char path[MAX_PATH];
    host_path((int16_t)RD16(pb + IO_VREFNUM), RD32(pb + IO_NAMEPTR), path, sizeof path);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) { result(pb, fnfErr); return; }
    uint8_t info[8];
    for (int i = 0; i < 8; i++) info[i] = (uint8_t)RD8(pb + IO_FLFNDRINFO + i);
    set_finder_info(path, info);
    result(pb, noErr);
}

static void t_GetEOF(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    HostFile *f = file_of((int16_t)RD16(pb + IO_REFNUM));
    if (!f) { result(pb, rfNumErr); return; }
    WR32(pb + IO_MISC, GetFileSize(f->h, NULL));
    result(pb, noErr);
}

static void t_SetEOF(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    HostFile *f = file_of((int16_t)RD16(pb + IO_REFNUM));
    if (!f) { result(pb, rfNumErr); return; }
    LONG cur = (LONG)SetFilePointer(f->h, 0, NULL, FILE_CURRENT);
    SetFilePointer(f->h, (LONG)RD32(pb + IO_MISC), NULL, FILE_BEGIN);
    BOOL ok = SetEndOfFile(f->h);
    SetFilePointer(f->h, cur, NULL, FILE_BEGIN);
    result(pb, ok ? noErr : (int16_t)ioErr);
}

static void t_FlushVol(uint32_t op) { (void)op; result(A(0), noErr); }

static void t_FSDispatch(uint32_t op) {
    (void)op;
    uint32_t pb = A(0);
    switch (D(0) & 0xFFFF) {
    case 0x1A: /* PBHOpenDF */
    case 0x01: /* PBOpenWD-free variants map to the same open */
        open_common(pb, (int16_t)RD16(pb + IO_VREFNUM), RD32(pb + IO_NAMEPTR));
        break;
    default: rt_fatal("FSDispatch selector %04X not implemented", D(0) & 0xFFFF);
    }
}

static void t_HighLevelFSDispatch(uint32_t op) {
    (void)op;
    uint32_t sel = D(0) & 0xFF;
    if (sel != 1) rt_fatal("HighLevelFSDispatch selector %u not implemented", sel);
    /* FSMakeFSSpec(vRefNum, dirID, fileName, VAR spec): OSErr */
    uint32_t spec = pop_l(), name = pop_l();
    pop_l();
    int16_t vref = pop_w();
    char path[MAX_PATH], cname[256];
    host_path(vref, name, path, sizeof path);
    pstr_to_c(name, cname, sizeof cname);
    const char *base = strrchr(cname, ':');
    WR16(spec, (uint16_t)(vref ? vref : -1));
    WR32(spec + 2, 2);
    c_to_pstr(base ? base + 1 : cname, spec + 6);
    int16_t err = GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES ? fnfErr : noErr;
    ret_w((uint16_t)err);
    D(0) = (uint32_t)(int32_t)err;
}

/* ---- Standard File ------------------------------------------------------------------------- */
static void fill_reply(uint32_t reply, int good, const char *path) {
    for (int i = 0; i < 74; i++) WR8(reply + i, 0);
    WR8(reply, good ? 1 : 0);
    if (!good) return;
    char dir[MAX_PATH];
    strncpy(dir, path, MAX_PATH - 1);
    dir[MAX_PATH - 1] = 0;
    char *slash = strrchr(dir, '\\');
    const char *name = slash ? slash + 1 : path;
    if (slash) *slash = 0;
    char nm[64];
    strncpy(nm, name, 63);
    nm[63] = 0;
    uint8_t info[8];
    get_finder_info(path, info);
    for (int i = 0; i < 4; i++) WR8(reply + 2 + i, info[i]);
    WR16(reply + 6, (uint16_t)vref_for_dir(slash ? dir : plat_data_dir()));
    c_to_pstr(nm, reply + 10);
}

static void t_Pack3(uint32_t op) {
    (void)op;
    uint16_t sel = (uint16_t)pop_w();
    char out[MAX_PATH], prompt[256] = "", def[256] = "";
    if (sel == 1) { /* SFPutFile(where, prompt, origName, dlgHook, reply) */
        uint32_t reply = pop_l();
        pop_l();
        uint32_t orig = pop_l(), pr = pop_l();
        pop_l();
        if (pr) pstr_to_c(pr, prompt, sizeof prompt);
        if (orig) pstr_to_c(orig, def, sizeof def);
        int ok = plat_file_dialog(1, prompt, def, out, sizeof out);
        fill_reply(reply, ok, out);
    } else if (sel == 2) { /* SFGetFile(where, prompt, fileFilter, numTypes, typeList, dlgHook, reply) */
        uint32_t reply = pop_l();
        pop_l();
        pop_l();
        pop_w();
        pop_l();
        uint32_t pr = pop_l();
        pop_l();
        if (pr) pstr_to_c(pr, prompt, sizeof prompt);
        int ok = plat_file_dialog(0, prompt, "", out, sizeof out);
        fill_reply(reply, ok, out);
    } else {
        rt_fatal("Standard File selector %u not implemented", sel);
    }
}

void file_register(void) {
    TB(0xA000, t_Open);
    TB(0xA001, t_Close);
    TB(0xA002, t_Read);
    TB(0xA003, t_Write);
    TB(0xA008, t_Create);
    TB(0xA009, t_Delete);
    TB(0xA00C, t_GetFileInfo);
    TB(0xA00D, t_SetFileInfo);
    TB(0xA011, t_GetEOF);
    TB(0xA012, t_SetEOF);
    TB(0xA013, t_FlushVol);
    TB(0xA060, t_FSDispatch);
    TB(0xAA52, t_HighLevelFSDispatch);
    TB(0xA9EA, t_Pack3);
}
