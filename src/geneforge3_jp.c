// Geneforge 3 - Japanese text support
//
// Proxy dsound.dll (every export is passed to the system dsound.dll). The game draws text with GDI
// after converting its byte strings with MultiByteToWideChar(CP_THREAD_ACP). The DLL
//   * reads the game's text as EUC-JP (code page 20932), but only inside the two text functions
//     (the game converts file paths with the same code page, and those must stay as they are);
//   * returns Japanese for the exe's string table, dialogs and embedded strings;
//   * redirects the data files (scripts, scenario, pictures) to translated copies.
// All places in the exe are found by searching (byte patterns, import names, English text).
// The game's own files are never changed. Removing dsound.dll restores the English game.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

static BYTE *g_base;
#define VA(x) ((void *)(g_base + ((DWORD)(x) - 0x400000)))
#define GAME_CP 20932 /* EUC-JP */
static int g_eucjp = 1; // used by to_game_encoding(): game text is EUC-JP

// ---------------------------------------------------------------- logging
static FILE *g_log;
static void jp_log(const char *fmt, ...)
{
    va_list ap;
    if (!g_log)
        return;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);
}

// ---------------------------------------------------------------- exe string replacement
//
// geneforge3_jp_exe.tsv (UTF-8, tab separated): va, sink, refs, english, japanese.
// For every row with a translation we check that the exe really has the English
// string at that address, then rewrite every relocated pointer to it (code
// immediates and data tables, found via the exe's base relocation table) so it
// points at the translated string instead. The exe file itself is untouched.


typedef struct
{
    DWORD oldPtr;
    DWORD newPtr;
} StrMap;
#define STRMAP_SIZE 4096
static StrMap g_strmap[STRMAP_SIZE];
static int g_strmapCount;

static void strmap_put(DWORD oldPtr, DWORD newPtr)
{
    DWORD h = (oldPtr * 2654435761u) & (STRMAP_SIZE - 1);
    while (g_strmap[h].oldPtr && g_strmap[h].oldPtr != oldPtr)
        h = (h + 1) & (STRMAP_SIZE - 1);
    if (!g_strmap[h].oldPtr)
        g_strmapCount++;
    g_strmap[h].oldPtr = oldPtr;
    g_strmap[h].newPtr = newPtr;
}
static DWORD strmap_get(DWORD oldPtr)
{
    DWORD h = (oldPtr * 2654435761u) & (STRMAP_SIZE - 1);
    while (g_strmap[h].oldPtr)
    {
        if (g_strmap[h].oldPtr == oldPtr)
            return g_strmap[h].newPtr;
        h = (h + 1) & (STRMAP_SIZE - 1);
    }
    return 0;
}

// In-place unescape of \n \r \t \\ (as written by the exporter).
static void unescape(char *s)
{
    char *o = s;
    for (; *s; s++)
    {
        if (*s == '\\' && s[1])
        {
            s++;
            *o++ = *s == 'n' ? '\n' : *s == 'r' ? '\r' : *s == 't' ? '\t' : *s;
        }
        else
            *o++ = *s;
    }
    *o = 0;
}

// UTF-8 -> game encoding (EUC-JP or UTF-8). Returns malloc'd string.
static char *to_game_encoding(const char *utf8, int *unmappable)
{
    int wn = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0), i, n;
    WCHAR *w;
    char *out;
    BOOL usedDefault = FALSE;
    *unmappable = 0;
    if (!g_eucjp)
        return _strdup(utf8);
    w = (WCHAR *)malloc(wn * sizeof(WCHAR));
    MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, wn);
    for (i = 0; i < wn; i++) // same normalisation as tools/jpconv.py
        switch (w[i])
        {
        case 0xFF5E: w[i] = 0x301C; break;
        case 0xFF0D: w[i] = 0x2212; break;
        case 0x2225: w[i] = 0x2016; break;
        }
    n = WideCharToMultiByte(20932, 0, w, wn, NULL, 0, NULL, NULL);
    out = (char *)malloc(n + 1);
    WideCharToMultiByte(20932, 0, w, wn, out, n, "?", &usedDefault);
    out[n] = 0;
    *unmappable = usedDefault;
    free(w);
    return out;
}

static int g_forceScan; // [debug] force_scan=1: search everything as for another build (tests the search)

static int __cdecl my_sprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    if (strchr(fmt, '$'))
        r = _vsprintf_p(buf, 65536, fmt, ap); // supports %1$s style reordering
    else
        r = vsprintf(buf, fmt, ap);
    va_end(ap);
    // a message line is cut to 79 bytes: do not leave the first half of a character at the end
    if (!strcmp(fmt, "%-79.79s"))
    {
        BYTE *q = (BYTE *)buf;
        while (*q)
        {
            if (*q < 0x80)
                q++;
            else if (q[1] >= 0xa1)
                q += 2;
            else
                *q++ = ' ';
        }
    }
    return r;
}

static void install_sprintf_hook(void); // needs the hook points

// Other builds keep the same strings at other addresses. A string is identified by its
// text and by how many relocated pointers refer to it (the "refs" column, counted in
// the Steam build), so short texts that also occur as plain data are not mistaken.
static DWORD *g_relocTargets; // values of all relocated pointers, sorted
static int g_relocCount;

static int cmp_dword(const void *a, const void *b)
{
    DWORD x = *(const DWORD *)a, y = *(const DWORD *)b;
    return x < y ? -1 : x > y;
}

static void build_reloc_targets(void)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY *rd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    BYTE *rel = g_base + rd->VirtualAddress, *end = rel + rd->Size;
    int cap = rd->Size / 2 + 1;
    g_relocTargets = (DWORD *)malloc(cap * sizeof(DWORD));
    g_relocCount = 0;
    while (g_relocTargets && rd->VirtualAddress && rel < end)
    {
        IMAGE_BASE_RELOCATION *blk = (IMAGE_BASE_RELOCATION *)rel;
        WORD *e = (WORD *)(blk + 1);
        int n = (blk->SizeOfBlock - sizeof *blk) / 2, i;
        if (blk->SizeOfBlock < sizeof *blk)
            break;
        for (i = 0; i < n && g_relocCount < cap; i++)
            if ((e[i] >> 12) == IMAGE_REL_BASED_HIGHLOW)
                g_relocTargets[g_relocCount++] = *(DWORD *)(g_base + blk->VirtualAddress + (e[i] & 0xfff));
        rel += blk->SizeOfBlock;
    }
    if (g_relocTargets)
        qsort(g_relocTargets, g_relocCount, sizeof(DWORD), cmp_dword);
}

static int reloc_refs(DWORD ptr)
{
    int lo = 0, hi = g_relocCount, n = 0;
    while (lo < hi)
    {
        int mid = (lo + hi) / 2;
        if (g_relocTargets[mid] < ptr)
            lo = mid + 1;
        else
            hi = mid;
    }
    while (lo + n < g_relocCount && g_relocTargets[lo + n] == ptr)
        n++;
    return n;
}

// True when some relocated pointer points inside [ptr+1, ptr+len]: the compiler inlined a copy of
// this short string as 4-byte loads (mov eax,[s]; mov eax,[s+4] ...). Redirecting only the pointer
// to the first byte would mix the first 4 bytes of the translation with the rest of the English
// ("筋力ngth"), so such strings are overwritten in place instead.
static int reloc_interior(DWORD ptr, size_t len)
{
    int lo = 0, hi = g_relocCount;
    while (lo < hi)
    {
        int mid = (lo + hi) / 2;
        if (g_relocTargets[mid] <= ptr)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < g_relocCount && g_relocTargets[lo] <= ptr + len;
}

// Returns the RVA of a whole NUL-terminated occurrence of s in the data sections with
// exactly `refs` references (refs < 0: any number above zero) that is not in used[].
static DWORD find_string_rva(const char *s, int refs, const DWORD *used, int nUsed)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    size_t len = strlen(s);
    int i, j, r;
    if (!len)
        return 0;
    if (!g_relocTargets)
        build_reloc_targets();
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++)
    {
        BYTE *a, *p, *end;
        if ((sec[i].Characteristics & IMAGE_SCN_CNT_CODE) || !(sec[i].Characteristics & IMAGE_SCN_CNT_INITIALIZED_DATA))
            continue;
        a = g_base + sec[i].VirtualAddress;
        end = a + min(sec[i].Misc.VirtualSize, sec[i].SizeOfRawData);
        for (p = a; p + len < end; p++)
            if (*p == (BYTE)s[0] && (p == a || p[-1] == 0) && p[len] == 0 && memcmp(p, s, len) == 0)
            {
                DWORD rva = (DWORD)(p - g_base);
                r = reloc_refs((DWORD)p);
                for (j = 0; j < nUsed && used[j] != rva; j++)
                    ;
                if (j == nUsed && (refs < 0 ? r > 0 : r == refs))
                    return rva;
                p += len;
            }
    }
    return 0;
}

static void load_exe_strings(const char *dir)
{
    DWORD *used = (DWORD *)calloc(4096, sizeof(DWORD)); // RVAs of strings already taken
    int nUsed = 0, foundBySearch = 0;
    char path[MAX_PATH];
    FILE *f;
    long size;
    char *buf, *line, *next;
    int lineno = 0, ok = 0, skipped = 0, inPlace = 0;
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + dos->e_lfanew);
    DWORD imageSize = nt->OptionalHeader.SizeOfImage;

    _snprintf(path, sizeof path, "%s\\geneforge3_jp_exe.tsv", dir);
    f = fopen(path, "rb");
    if (!f)
    {
        jp_log("no %s (exe strings stay English)\n", path);
        free(used);
        return;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (char *)malloc(size + 1);
    fread(buf, 1, size, f);
    buf[size] = 0;
    fclose(f);
    if (!g_relocTargets)
        build_reloc_targets();

    for (line = buf; line && *line; line = next)
    {
        char *col[5] = {0};
        char *p;
        int c = 0, unmappable;
        DWORD va, rva;
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        lineno++;
        if ((p = strchr(line, '\r')) != NULL)
            *p = 0;
        if (lineno == 1 && (strncmp(line, "va\t", 3) == 0 || strncmp(line, "\xEF\xBB\xBFva\t", 6) == 0))
            continue;
        col[0] = line;
        for (p = line; *p && c < 4; p++)
            if (*p == '\t')
            {
                *p = 0;
                col[++c] = p + 1;
            }
        if (c < 4 || !col[4][0])
            continue; // untranslated
        unescape(col[3]);
        unescape(col[4]);
        va = strtoul(col[0], NULL, 16);
        rva = va - 0x400000;
        if (g_forceScan || va < 0x400000 || rva >= imageSize || strcmp((char *)g_base + rva, col[3]) != 0)
        {
            // not at the Steam build's address: look for the same text elsewhere
            char *e;
            long refs = strtol(col[2], &e, 10);
            rva = find_string_rva(col[3], (e != col[2] && refs > 0) ? (int)refs : -1, used, nUsed);
            if (!rva)
            {
                jp_log("exe_tsv line %d: English text not found in this exe (%s), skipped\n", lineno, col[0]);
                skipped++;
                continue;
            }
            if (rva != va - 0x400000)
                foundBySearch++;
        }
        if (nUsed < 4096)
            used[nUsed++] = rva;
        {
            char *jp = to_game_encoding(col[4], &unmappable);
            if (unmappable)
                jp_log("exe_tsv line %d: characters not in EUC-JP were replaced with '?'\n", lineno);
            if (strstr(col[1], "float") && strlen(jp) > 39)
                jp_log("exe_tsv line %d: floating text is %u bytes (max 39), it will not be shown\n", lineno, (unsigned)strlen(jp));
            if (g_relocTargets && reloc_interior((DWORD)(g_base + rva), strlen((char *)g_base + rva)))
            {
                BYTE *s = g_base + rva;
                size_t elen = strlen((char *)s), jl = strlen(jp);
                if (jl <= elen)
                {
                    DWORD old;
                    VirtualProtect(s, elen + 1, PAGE_READWRITE, &old);
                    memcpy(s, jp, jl + 1);
                    VirtualProtect(s, elen + 1, old, &old);
                    inPlace++;
                    ok++;
                }
                else
                {
                    jp_log("exe_tsv line %d: %s is copied 4 bytes at a time and the translation is longer than the English (%u > %u bytes), left English\n",
                           lineno, col[0], (unsigned)jl, (unsigned)elen);
                    skipped++;
                }
                continue;
            }
            strmap_put((DWORD)(g_base + rva), (DWORD)jp);
            ok++;
        }
    }
    free(buf);
    free(used);
    free(g_relocTargets);
    g_relocTargets = NULL;
    if (foundBySearch)
        jp_log("exe strings: %d found at other addresses than in the Steam build\n", foundBySearch);

    // Walk the exe's base relocations and redirect every pointer to a translated string.
    {
        IMAGE_DATA_DIRECTORY *rd = &nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
        BYTE *rel = g_base + rd->VirtualAddress, *end = rel + rd->Size;
        int patched = 0;
        while (rd->VirtualAddress && rel < end)
        {
            IMAGE_BASE_RELOCATION *blk = (IMAGE_BASE_RELOCATION *)rel;
            WORD *e = (WORD *)(blk + 1);
            int n = (blk->SizeOfBlock - sizeof *blk) / 2, i;
            if (blk->SizeOfBlock < sizeof *blk)
                break;
            for (i = 0; i < n; i++)
            {
                if ((e[i] >> 12) == IMAGE_REL_BASED_HIGHLOW)
                {
                    DWORD *site = (DWORD *)(g_base + blk->VirtualAddress + (e[i] & 0xfff));
                    DWORD np = strmap_get(*site);
                    if (np)
                    {
                        DWORD old;
                        VirtualProtect(site, 4, PAGE_EXECUTE_READWRITE, &old);
                        *site = np;
                        VirtualProtect(site, 4, old, &old);
                        patched++;
                    }
                }
            }
            rel += blk->SizeOfBlock;
        }
        FlushInstructionCache(GetCurrentProcess(), NULL, 0);
        jp_log("exe strings: %d translated (%d written in place), %d skipped, %d references patched\n", ok, inPlace, skipped, patched);
    }
    install_sprintf_hook();
}

// ---------------------------------------------------------------- dsound passthrough
static FARPROC real_dsound(const char *name)
{
    static HMODULE real;
    if (!real)
    {
        WCHAR path[MAX_PATH];
        GetSystemDirectoryW(path, MAX_PATH - 16);
        wcscat(path, L"\\dsound.dll");
        real = LoadLibraryW(path);
    }
    return real ? GetProcAddress(real, name) : NULL;
}
HRESULT WINAPI jp_DirectSoundCreate(void *a, void *b, void *c)
{
    HRESULT(WINAPI * fn)(void *, void *, void *) = (void *)real_dsound("DirectSoundCreate");
#ifdef GF3JP_TEST
    return E_FAIL; // silent tests
#endif
    return fn ? fn(a, b, c) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundEnumerateA(void *a0, void *a1)
{
    HRESULT(WINAPI * fn)(void *, void *) = (void *)real_dsound("DirectSoundEnumerateA");
    return fn ? fn(a0, a1) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundEnumerateW(void *a0, void *a1)
{
    HRESULT(WINAPI * fn)(void *, void *) = (void *)real_dsound("DirectSoundEnumerateW");
    return fn ? fn(a0, a1) : E_FAIL;
}
HRESULT WINAPI jp_DllCanUnloadNow(void)
{
    HRESULT(WINAPI * fn)(void) = (void *)real_dsound("DllCanUnloadNow");
    return fn ? fn() : E_FAIL;
}
HRESULT WINAPI jp_DllGetClassObject(void *a0, void *a1, void *a2)
{
    HRESULT(WINAPI * fn)(void *, void *, void *) = (void *)real_dsound("DllGetClassObject");
    return fn ? fn(a0, a1, a2) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundCaptureCreate(void *a0, void *a1, void *a2)
{
    HRESULT(WINAPI * fn)(void *, void *, void *) = (void *)real_dsound("DirectSoundCaptureCreate");
    return fn ? fn(a0, a1, a2) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundCaptureEnumerateA(void *a0, void *a1)
{
    HRESULT(WINAPI * fn)(void *, void *) = (void *)real_dsound("DirectSoundCaptureEnumerateA");
    return fn ? fn(a0, a1) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundCaptureEnumerateW(void *a0, void *a1)
{
    HRESULT(WINAPI * fn)(void *, void *) = (void *)real_dsound("DirectSoundCaptureEnumerateW");
    return fn ? fn(a0, a1) : E_FAIL;
}
HRESULT WINAPI jp_GetDeviceID(void *a0, void *a1)
{
    HRESULT(WINAPI * fn)(void *, void *) = (void *)real_dsound("GetDeviceID");
    return fn ? fn(a0, a1) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundFullDuplexCreate(void *a0, void *a1, void *a2, void *a3, void *a4, void *a5, void *a6, void *a7, void *a8, void *a9)
{
    HRESULT(WINAPI * fn)(void *, void *, void *, void *, void *, void *, void *, void *, void *, void *) = (void *)real_dsound("DirectSoundFullDuplexCreate");
    return fn ? fn(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundCreate8(void *a0, void *a1, void *a2)
{
    HRESULT(WINAPI * fn)(void *, void *, void *) = (void *)real_dsound("DirectSoundCreate8");
    return fn ? fn(a0, a1, a2) : E_FAIL;
}
HRESULT WINAPI jp_DirectSoundCaptureCreate8(void *a0, void *a1, void *a2)
{
    HRESULT(WINAPI * fn)(void *, void *, void *) = (void *)real_dsound("DirectSoundCaptureCreate8");
    return fn ? fn(a0, a1, a2) : E_FAIL;
}

// ---------------------------------------------------------------- translated data files (drop-in mode)
// The game's own files are never changed. geneforge3_jp\jp_patch.bin holds deltas against the
// original files; on start-up they are applied into geneforge3_jp\cache\ (only when the
// original's SHA-256 matches), and the exe's CreateFileA/W and FindFirstFileExA are
// redirected there. Removing dsound.dll restores the English game.
typedef struct
{
    DWORD h[8];
    BYTE buf[64];
    unsigned __int64 len;
    int n;
} Sha256;

static const DWORD kShaK[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha_block(Sha256 *s, const BYTE *p)
{
    DWORD w[64], a, b, c, d, e, f, g, h, t1, t2;
    int i;
    for (i = 0; i < 16; i++)
        w[i] = (DWORD)p[i * 4] << 24 | (DWORD)p[i * 4 + 1] << 16 | (DWORD)p[i * 4 + 2] << 8 | p[i * 4 + 3];
    for (i = 16; i < 64; i++)
        w[i] = (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10)) + w[i - 7] +
               (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 16];
    a = s->h[0], b = s->h[1], c = s->h[2], d = s->h[3], e = s->h[4], f = s->h[5], g = s->h[6], h = s->h[7];
    for (i = 0; i < 64; i++)
    {
        t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + kShaK[i] + w[i];
        t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g, g = f, f = e, e = d + t1, d = c, c = b, b = a, a = t1 + t2;
    }
    s->h[0] += a, s->h[1] += b, s->h[2] += c, s->h[3] += d, s->h[4] += e, s->h[5] += f, s->h[6] += g, s->h[7] += h;
}

static void sha256(const BYTE *data, DWORD size, BYTE out[32])
{
    static const DWORD init[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    Sha256 s;
    DWORD i;
    unsigned __int64 bits = (unsigned __int64)size * 8;
    memcpy(s.h, init, sizeof init);
    for (i = 0; i + 64 <= size; i += 64)
        sha_block(&s, data + i);
    s.n = size - i;
    memcpy(s.buf, data + i, s.n);
    s.buf[s.n++] = 0x80;
    if (s.n > 56)
    {
        memset(s.buf + s.n, 0, 64 - s.n);
        sha_block(&s, s.buf);
        s.n = 0;
    }
    memset(s.buf + s.n, 0, 56 - s.n);
    for (i = 0; i < 8; i++)
        s.buf[56 + i] = (BYTE)(bits >> (56 - 8 * i));
    sha_block(&s, s.buf);
    for (i = 0; i < 8; i++)
    {
        out[i * 4] = (BYTE)(s.h[i] >> 24);
        out[i * 4 + 1] = (BYTE)(s.h[i] >> 16);
        out[i * 4 + 2] = (BYTE)(s.h[i] >> 8);
        out[i * 4 + 3] = (BYTE)s.h[i];
    }
}

static BYTE *read_all(const char *path, DWORD *size)
{
    FILE *f = fopen(path, "rb");
    long n;
    BYTE *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = (BYTE *)malloc(n > 0 ? n : 1);
    if (buf && fread(buf, 1, n, f) != (size_t)n)
    {
        free(buf);
        buf = NULL;
    }
    fclose(f);
    *size = (DWORD)n;
    return buf;
}

static void make_parent_dirs(const char *path)
{
    char tmp[MAX_PATH];
    char *p;
    lstrcpynA(tmp, path, MAX_PATH);
    for (p = tmp + 3; *p; p++)
        if (*p == '\\')
        {
            *p = 0;
            CreateDirectoryA(tmp, NULL);
            *p = '\\';
        }
}

#define MAX_REDIRECTS 1024
typedef struct
{
    char rel[MAX_PATH];   // lower case, '\' separated, relative to the game folder
    char cache[MAX_PATH]; // translated copy
} Redirect;
static Redirect *g_redir;
static int g_redirCount;
static char g_gameDirLower[MAX_PATH];
static int g_gameDirLen;

static void lower_path(char *s)
{
    for (; *s; s++)
        *s = *s == '/' ? '\\' : (*s >= 'A' && *s <= 'Z') ? *s + 32 : *s;
}

static const char *redirect_for(const char *path)
{
    char full[MAX_PATH * 2];
    DWORD n;
    int i;
    if (!g_redirCount || !path)
        return NULL;
    n = GetFullPathNameA(path, sizeof full, full, NULL);
    if (!n || n >= sizeof full)
        return NULL;
    lower_path(full);
    if (strncmp(full, g_gameDirLower, g_gameDirLen) != 0 || full[g_gameDirLen] != '\\')
        return NULL;
    for (i = 0; i < g_redirCount; i++)
        if (strcmp(full + g_gameDirLen + 1, g_redir[i].rel) == 0)
            return g_redir[i].cache;
    return NULL;
}

typedef HANDLE(WINAPI *CreateFileA_t)(LPCSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
typedef HANDLE(WINAPI *CreateFileW_t)(LPCWSTR, DWORD, DWORD, LPSECURITY_ATTRIBUTES, DWORD, DWORD, HANDLE);
static CreateFileA_t g_realCreateFileA;
static CreateFileW_t g_realCreateFileW;
static int g_redirLogged;

static void log_redirect(const char *from, const char *to)
{
    if (g_redirLogged < 5) // the first few, to confirm the redirect works
    {
        g_redirLogged++;
        jp_log("redirect %s -> %s\n", from, to);
    }
}

static HANDLE WINAPI my_CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                   DWORD disp, DWORD flags, HANDLE tmpl)
{
    const char *to = (access & (GENERIC_WRITE | GENERIC_ALL)) ? NULL : redirect_for(name);
    if (to)
    {
        log_redirect(name, to);
        name = to;
    }
    return g_realCreateFileA(name, access, share, sa, disp, flags, tmpl);
}

static HANDLE WINAPI my_CreateFileW(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES sa,
                                   DWORD disp, DWORD flags, HANDLE tmpl)
{
    char a[MAX_PATH * 2];
    WCHAR w[MAX_PATH];
    const char *to = NULL;
    if (name && !(access & (GENERIC_WRITE | GENERIC_ALL)) && g_redirCount &&
        WideCharToMultiByte(CP_ACP, 0, name, -1, a, sizeof a, NULL, NULL))
        to = redirect_for(a);
    if (to && MultiByteToWideChar(CP_ACP, 0, to, -1, w, MAX_PATH))
    {
        log_redirect(a, to);
        name = w;
    }
    return g_realCreateFileW(name, access, share, sa, disp, flags, tmpl);
}


// Replace one entry of the exe's import address table; returns the original function.
static void *patch_iat(const char *dll, const char *func, void *hook)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + dos->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(g_base + dir.VirtualAddress);
    for (; dir.VirtualAddress && d->Name; d++)
    {
        IMAGE_THUNK_DATA *names, *addrs;
        if (_stricmp((const char *)(g_base + d->Name), dll) != 0)
            continue;
        names = (IMAGE_THUNK_DATA *)(g_base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
        addrs = (IMAGE_THUNK_DATA *)(g_base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, addrs++)
        {
            IMAGE_IMPORT_BY_NAME *ibn;
            DWORD old;
            void *orig;
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal))
                continue;
            ibn = (IMAGE_IMPORT_BY_NAME *)(g_base + names->u1.AddressOfData);
            if (strcmp((const char *)ibn->Name, func) != 0)
                continue;
            orig = (void *)addrs->u1.Function;
            VirtualProtect(&addrs->u1.Function, sizeof(DWORD), PAGE_READWRITE, &old);
            addrs->u1.Function = (DWORD)hook;
            VirtualProtect(&addrs->u1.Function, sizeof(DWORD), old, &old);
            return orig;
        }
    }
    return NULL;
}

static DWORD rd32(const BYTE *p) { return *(const DWORD *)p; }

// Apply one patch entry; returns a malloc'ed buffer of dst_len bytes or NULL.
static BYTE *apply_entry(const BYTE *ops, DWORD count, const BYTE *src, DWORD srcLen, DWORD dstLen)
{
    BYTE *o = (BYTE *)malloc(dstLen ? dstLen : 1);
    DWORD k, w = 0;
    for (k = 0; o && k < count; k++)
    {
        BYTE t = *ops++;
        DWORD off, len, i;
        if (t == 2)
        {
            len = rd32(ops), ops += 4;
            if (w + len > dstLen)
                goto bad;
            memcpy(o + w, ops, len);
            ops += len;
        }
        else
        {
            off = rd32(ops), len = rd32(ops + 4), ops += 8;
            if (w + len > dstLen || !srcLen)
                goto bad;
            if (t == 1)
            {
                if (off + len > srcLen)
                    goto bad;
                memcpy(o + w, src + off, len);
            }
            else
            {
                for (i = 0; i < len; i++)
                    o[w + i] = (BYTE)(ops[i] + src[(off + i) % srcLen]);
                ops += len;
            }
        }
        w += len;
    }
    if (o && w == dstLen)
        return o;
bad:
    free(o);
    return NULL;
}

// Skip over the ops of one entry (to reach the next entry).
static const BYTE *skip_ops(const BYTE *p, DWORD count)
{
    DWORD k;
    for (k = 0; k < count; k++)
    {
        BYTE t = *p++;
        p += t == 1 ? 8 : t == 2 ? 4 + rd32(p) : 8 + rd32(p + 4);
    }
    return p;
}

static void prepare_redirects(const char *gameDir, const char *dataDir)
{
    char path[MAX_PATH], stampPath[MAX_PATH], line[MAX_PATH + 64];
    BYTE *patch, h[32];
    const BYTE *p, *end;
    DWORD size, n, i;
    WIN32_FILE_ATTRIBUTE_DATA pa;
    char *stamps = NULL; // old stamp file contents, searched by line
    DWORD stampsLen = 0;
    FILE *out;
    int made = 0, reused = 0, already = 0, mismatch = 0;

    _snprintf(path, sizeof path, "%s\\jp_patch.bin", dataDir);
    patch = read_all(path, &size);
    if (!patch)
    {
        jp_log("no %s (data files are used as they are)\n", path);
        return;
    }
    if (size < 12 || memcmp(patch, "AJPATCH1", 8) != 0 || !GetFileAttributesExA(path, GetFileExInfoStandard, &pa))
    {
        jp_log("%s is broken\n", path);
        free(patch);
        return;
    }
    lstrcpynA(g_gameDirLower, gameDir, MAX_PATH);
    lower_path(g_gameDirLower);
    g_gameDirLen = (int)strlen(g_gameDirLower);
    g_redir = (Redirect *)calloc(MAX_REDIRECTS, sizeof(Redirect));

    // A stamp line per cached file: "rel <TAB> original size <TAB> original mtime <TAB> patch stamp".
    // A cached file is reused while the original and the patch file are unchanged.
    _snprintf(stampPath, sizeof stampPath, "%s\\cache\\stamp.txt", dataDir);
    stamps = (char *)read_all(stampPath, &stampsLen);
    if (stamps)
    {
        // keep a leading '\n' so that a search for "\n<line>" only matches whole lines
        char *s = (char *)malloc(stampsLen + 2);
        s[0] = '\n';
        memcpy(s + 1, stamps, stampsLen);
        s[stampsLen + 1] = 0;
        free(stamps);
        stamps = s;
    }
    make_parent_dirs(stampPath);
    out = fopen(stampPath, "wb");

    n = rd32(patch + 8);
    p = patch + 12;
    end = patch + size;
    for (i = 0; i < n && p < end && g_redirCount < MAX_REDIRECTS; i++)
    {
        char rel[MAX_PATH], target[MAX_PATH], cache[MAX_PATH], *q;
        WORD plen = *(const WORD *)p;
        const BYTE *srcHash, *dstHash, *ops;
        DWORD srcLen, dstLen, count;
        WIN32_FILE_ATTRIBUTE_DATA fa;
        p += 2;
        if (plen >= MAX_PATH)
            break;
        memcpy(rel, p, plen);
        rel[plen] = 0;
        p += plen;
        srcLen = rd32(p), srcHash = p + 4, p += 36;
        dstLen = rd32(p), dstHash = p + 4, p += 36;
        count = rd32(p), p += 4;
        ops = p;
        p = skip_ops(p, count);
        for (q = rel; *q; q++)
            if (*q == '/')
                *q = '\\';
        _snprintf(target, sizeof target, "%s\\%s", gameDir, rel);
        _snprintf(cache, sizeof cache, "%s\\cache\\%s", dataDir, rel);
        if (!GetFileAttributesExA(target, GetFileExInfoStandard, &fa))
            continue;
        _snprintf(line, sizeof line, "\n%s\t%lu\t%lu.%lu\t%lu.%lu\n", rel, fa.nFileSizeLow,
                  fa.ftLastWriteTime.dwHighDateTime, fa.ftLastWriteTime.dwLowDateTime,
                  pa.ftLastWriteTime.dwHighDateTime, pa.ftLastWriteTime.dwLowDateTime);
        if (stamps && strstr(stamps, line) && GetFileAttributesExA(cache, GetFileExInfoStandard, &fa) &&
            fa.nFileSizeLow == dstLen)
        {
            reused++;
        }
        else
        {
            DWORD olen;
            BYTE *orig = read_all(target, &olen), *res = NULL;
            if (!orig)
                continue;
            sha256(orig, olen, h);
            if (olen == dstLen && memcmp(h, dstHash, 32) == 0)
            {
                already++; // the game file is already the Japanese one
                free(orig);
                continue;
            }
            if (olen == srcLen && memcmp(h, srcHash, 32) == 0)
                res = apply_entry(ops, count, orig, olen, dstLen);
            if (res)
                sha256(res, dstLen, h);
            if (!res || memcmp(h, dstHash, 32) != 0)
            {
                if (mismatch++ < 10)
                    jp_log("not translated (the original differs): %s\n", rel);
                free(orig);
                free(res);
                continue;
            }
            {
                FILE *f;
                make_parent_dirs(cache);
                f = fopen(cache, "wb");
                if (!f || fwrite(res, 1, dstLen, f) != dstLen)
                {
                    jp_log("cannot write %s\n", cache);
                    if (f)
                        fclose(f);
                    free(orig);
                    free(res);
                    continue;
                }
                fclose(f);
            }
            made++;
            free(orig);
            free(res);
        }
        if (out)
            fputs(line + 1, out);
        lstrcpynA(g_redir[g_redirCount].rel, rel, MAX_PATH);
        lower_path(g_redir[g_redirCount].rel);
        lstrcpynA(g_redir[g_redirCount].cache, cache, MAX_PATH);
        g_redirCount++;
    }
    if (out)
        fclose(out);
    free(stamps);
    free(patch);
    jp_log("data files: %d translated (%d built, %d cached), %d already Japanese, %d left as they are\n",
           g_redirCount, made, reused, already, mismatch);
    if (!g_redirCount)
        return;
    g_realCreateFileA = (CreateFileA_t)patch_iat("kernel32.dll", "CreateFileA", (void *)my_CreateFileA);
    g_realCreateFileW = (CreateFileW_t)patch_iat("kernel32.dll", "CreateFileW", (void *)my_CreateFileW);
    if (!g_realCreateFileA)
        g_realCreateFileA = CreateFileA;
    if (!g_realCreateFileW)
        g_realCreateFileW = CreateFileW;
    jp_log("file redirect installed\n");
}



// ---------------------------------------------------------------- finding the hook points
// Every address the DLL uses is located at start-up with the byte patterns made by
// tools/gen_hooks.py from the Steam build (absolute addresses and call targets are wildcards),
// so that other builds of the same game can work too. In the Steam build each pattern is first
// checked at its known place; otherwise the whole code section is searched and only a unique
// match is used. Variables are read from the instructions of the functions found.
// When anything is missing, nothing is changed and the game runs in English.
typedef struct
{
    const char *name;
    DWORD steamVa;
    const char *pat;
} HookPat;
typedef struct
{
    const char *name;
    int pat, kind, off;
    DWORD steamVal;
} HookVal;
enum { HK_START, HK_ABS, HK_CALL };

#include "hooks_gf3.inc"

static DWORD g_hv[HV_COUNT];   // Steam-build style addresses (use with VA())
static BYTE *g_codeStart, *g_codeEnd;
static int g_forceScan;        // [debug] force_scan: 1 = always search, 2 = pretend one is missing

static int hook_parse(const char *s, BYTE *bytes, BYTE *mask)
{
    int n = 0;
    while (*s)
    {
        if (*s == ' ')
        {
            s++;
            continue;
        }
        if (s[0] == '?')
            bytes[n] = 0, mask[n] = 0;
        else
            bytes[n] = (BYTE)strtoul(s, NULL, 16), mask[n] = 1;
        n++;
        s += 2;
    }
    return n;
}

static int hook_match(const BYTE *p, const BYTE *bytes, const BYTE *mask, int n)
{
    int i;
    if (p < g_codeStart || p + n > g_codeEnd)
        return 0;
    for (i = 0; i < n; i++)
        if (mask[i] && p[i] != bytes[i])
            return 0;
    return 1;
}

static BYTE *hook_find(const HookPat *pt, int *scanned)
{
    size_t len = strlen(pt->pat) / 3 + 2;
    BYTE *bytes = (BYTE *)malloc(len), *mask = (BYTE *)malloc(len), *p, *hit = NULL;
    int n = hook_parse(pt->pat, bytes, mask), hits = 0, first = 0;
    *scanned = 0;
    if (!g_forceScan && hook_match((BYTE *)VA(pt->steamVa), bytes, mask, n))
        hit = (BYTE *)VA(pt->steamVa); // the Steam build: the known place
    else
    {
        *scanned = 1;
        while (first < n && !mask[first])
            first++;
        for (p = g_codeStart; p + n <= g_codeEnd; p++)
            if (p[first] == bytes[first] && hook_match(p, bytes, mask, n))
            {
                hits++;
                hit = p;
            }
        if (hits != 1)
        {
            jp_log("pattern %s: %d matches\n", pt->name, hits);
            hit = NULL;
        }
    }
    free(bytes);
    free(mask);
    return hit;
}

static DWORD unreloc_va(DWORD runtime) { return runtime - (DWORD)g_base + 0x400000; }

// Fills g_hv. Returns 1 when every hook point was found.
static int resolve_hooks(const char *exeName)
{
    IMAGE_DOS_HEADER *dos = (IMAGE_DOS_HEADER *)g_base;
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(g_base + dos->e_lfanew);
    IMAGE_SECTION_HEADER *sec = IMAGE_FIRST_SECTION(nt);
    BYTE *m[HP_COUNT];
    int i, scanned = 0, ok = 1, same = 1;
    for (i = 0; i < nt->FileHeader.NumberOfSections; i++)
        if (sec[i].Characteristics & IMAGE_SCN_CNT_CODE)
        {
            g_codeStart = g_base + sec[i].VirtualAddress;
            g_codeEnd = g_codeStart + sec[i].Misc.VirtualSize;
            break;
        }
    if (!g_codeStart)
        return 0;
    for (i = 0; i < HP_COUNT; i++)
    {
        int s;
        m[i] = hook_find(&kHookPats[i], &s);
        scanned += s;
#ifdef GF3JP_TEST
        if (g_forceScan == 2 && i == HP_COUNT - 1)
            m[i] = NULL; // [debug] force_scan=2: pretend one is missing (tests the fall-back to English)
#endif
        if (!m[i])
        {
            jp_log("not found in this %s: %s\n", exeName, kHookPats[i].name);
            ok = 0;
        }
    }
    for (i = 0; i < HV_COUNT; i++)
    {
        const HookVal *v = &kHookVals[i];
        BYTE *p = m[v->pat];
        DWORD val = 0;
        if (p)
        {
            if (v->kind == HK_START)
                val = unreloc_va((DWORD)p + v->off);
            else if (v->kind == HK_ABS)
                val = unreloc_va(*(DWORD *)(p + v->off));
            else
                val = unreloc_va((DWORD)(p + v->off + 4) + *(DWORD *)(p + v->off));
        }
        g_hv[i] = val;
        if (val != v->steamVal)
        {
            same = 0;
            jp_log("  %-12s %06x (Steam build: %06x)\n", v->name, val, v->steamVal);
        }
    }
    jp_log("hook points: %s%s\n", same ? "same as the Steam build" : "differ from the Steam build (see above)",
           scanned ? (g_forceScan ? " [search forced by force_scan]" : " [searched]") : "");
    return ok;
}

// ---------------------------------------------------------------- config
static WCHAR g_fontFace[64] = L""; // empty: keep the game's fonts (Japanese comes from Windows' font linking)
static int g_sizeAdjust = 0;       // added to the height of every font the game makes

// The ini may be UTF-8 or Shift_JIS: read the face name as bytes and try both, so that names like
// "face=\u30E1\u30A4\u30EA\u30AA" work (GetPrivateProfileString would garble the UTF-8 one).
static void load_face(const char *ini)
{
    char line[256];
    WCHAR w[64];
    FILE *f = fopen(ini, "rb");
    if (!f)
        return;
    while (fgets(line, sizeof line, f))
    {
        char *p = line, *e;
        while (*p == ' ' || *p == '\t')
            p++;
        if (_strnicmp(p, "face", 4))
            continue;
        for (p += 4; *p == ' ' || *p == '\t'; p++)
            ;
        if (*p++ != '=')
            continue;
        while (*p == ' ' || *p == '\t' || *p == '"')
            p++;
        e = p + strlen(p);
        while (e > p && strchr(" \t\r\n\"", e[-1]))
            *--e = 0;
        if (*p && (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, -1, w, 64) ||
                   MultiByteToWideChar(932, 0, p, -1, w, 64)))
            lstrcpynW(g_fontFace, w, 32); // LF_FACESIZE
        break;
    }
    fclose(f);
}

static void load_config(const char *dir)
{
    char ini[MAX_PATH];
    _snprintf(ini, sizeof ini, "%s\\geneforge3_jp.ini", dir);
    load_face(ini);
    g_sizeAdjust = GetPrivateProfileIntA("font", "size_adjust", g_sizeAdjust, ini);
#ifdef GF3JP_TEST
    // 試験版（build.bat test）だけ: [debug] force_scan=1 で探索を強制、=2 で 1 つ見つからないふりをする
    g_forceScan = GetPrivateProfileIntA("debug", "force_scan", 0, ini);
#endif
}

// ---------------------------------------------------------------- text encoding
// The game converts text and file paths with CP_THREAD_ACP (3). Only the two text functions are
// switched to EUC-JP; paths keep the system code page (Japanese user names, OneDrive folders).
// CP_ACP is left alone, except for the conversion right after LoadStringW (see my_LoadStringW).
typedef int(WINAPI *MB2WC_t)(UINT, DWORD, LPCCH, int, LPWSTR, int);
typedef int(WINAPI *WC2MB_t)(UINT, DWORD, LPCWCH, int, LPSTR, int, LPCCH, LPBOOL);
static MB2WC_t g_realMB2WC;
static WC2MB_t g_realWC2MB;
static DWORD g_widthFn, g_widthEnd, g_drawFn, g_drawEnd; // the two functions that convert text
static volatile LONG g_nextAcpIsGame; // set by my_LoadStringW for the following CP_ACP conversion

static int WINAPI my_MultiByteToWideChar(UINT cp, DWORD flags, LPCCH s, int n, LPWSTR w, int wn)
{
    DWORD ra = (DWORD)_ReturnAddress();
    if (cp == CP_THREAD_ACP && ((ra >= g_widthFn && ra <= g_widthEnd) || (ra >= g_drawFn && ra <= g_drawEnd)))
    {
        cp = GAME_CP;
        flags = 0; // MB_PRECOMPOSED etc. are not accepted for 20932
    }
    return g_realMB2WC(cp, flags, s, n, w, wn);
}

static int WINAPI my_WideCharToMultiByte(UINT cp, DWORD flags, LPCWCH w, int wn, LPSTR s, int n,
                                         LPCCH def, LPBOOL used)
{
    if (cp == CP_ACP && InterlockedExchange(&g_nextAcpIsGame, 0))
    {
        cp = GAME_CP;
        flags = 0;
    }
    return g_realWC2MB(cp, flags, w, wn, s, n, def, used);
}

// ---------------------------------------------------------------- character counts
// The game passes strlen() of the byte string as the character count of the converted
// wide string. For Japanese (2 bytes a character) that runs past the end of the text:
// the width comes out too large and garbage is drawn after the text.
typedef int(WINAPI *DrawTextW_t)(HDC, LPCWSTR, int, LPRECT, UINT);
typedef BOOL(WINAPI *GetTextExtentPoint32W_t)(HDC, LPCWSTR, int, LPSIZE);
static DrawTextW_t g_realDrawTextW;
static GetTextExtentPoint32W_t g_realGTEP32W;

#ifdef GF3JP_TEST
static void test_text(HDC dc, LPCWSTR s, int n, LPRECT r, UINT fmt);
#endif
// The game limits the drawing area (SelectClipRgn) for the circles and boxes on the terrain and never
// removes the limit. Current Windows keeps it on the surface's DC, so a conversation that opens next
// was cut off at the right edge of the terrain view. Remove it before text and lines are drawn.
typedef BOOL(WINAPI *MoveToEx_t)(HDC, int, int, LPPOINT);
static MoveToEx_t g_realMoveToEx;

static BOOL WINAPI my_MoveToEx(HDC dc, int x, int y, LPPOINT pt)
{
    SelectClipRgn(dc, NULL);
    return g_realMoveToEx(dc, x, y, pt);
}

// DrawText breaks Japanese between any two characters, so a line could start with a closing bracket or
// a full stop. Break the lines here instead and give DrawText the finished lines. Every text of the
// game (also the measuring of the height) comes through my_DrawTextW, so both always agree.
static int no_line_start(WCHAR c)
{
    return c && wcschr(L"\u3001\u3002\uFF0C\uFF0E\u30FB\uFF1A\uFF1B\uFF1F\uFF01\u30FC\u2026\u2015\u301C\uFF5E\u3005"
                       L"\u300D\u300F\u3011\u3015\u3009\u300B\uFF09\uFF3D\uFF5D"
                       L"\u3041\u3043\u3045\u3047\u3049\u3063\u3083\u3085\u3087\u308E"
                       L"\u30A1\u30A3\u30A5\u30A7\u30A9\u30C3\u30E3\u30E5\u30E7\u30EE\u30F5\u30F6"
                       L",.:;!?)]}%", c) != NULL;
}

static int no_line_end(WCHAR c)
{
    return c && wcschr(L"\u300C\u300E\u3010\u3014\u3008\u300A\uFF08\uFF3B\uFF5B([{", c) != NULL;
}

static int can_break(WCHAR a, WCHAR b) // between a and b
{
    if (b == L' ' || a == L' ' || a == 0x3000)
        return 1;
    if (a < 0x2000 && b < 0x2000)
        return 0; // inside a word
    return !no_line_start(b) && !no_line_end(a);
}

// Returns the length written to out, or 0 when the text is left to DrawText.
static int wrap_japanese(HDC dc, const WCHAR *s, int n, int width, WCHAR *out, int max)
{
    int i, o = 0, cjk = 0;
    for (i = 0; i < n; i++)
        cjk |= s[i] >= 0x3000;
    if (!cjk || width <= 0)
        return 0;
    for (i = 0; i < n;)
    {
        int end = i, fit = 0, brk, k;
        SIZE sz;
        while (end < n && s[end] != L'\r' && s[end] != L'\n')
            end++;
        while (i < end)
        {
            if (!GetTextExtentExPointW(dc, s + i, end - i, width, &fit, NULL, &sz) || fit <= 0)
                return 0;
            brk = i + fit;
            if (brk < end)
            {
                for (k = brk; k > i && !can_break(s[k - 1], s[k]); k--)
                    ;
                if (k > i)
                    brk = k;
            }
            if (o + (brk - i) + 3 >= max)
                return 0;
            memcpy(out + o, s + i, (brk - i) * sizeof(WCHAR));
            o += brk - i;
            i = brk;
            if (i < end)
            {
                while (i < end && (s[i] == L' ' || s[i] == 0x3000)) // no blank at the start of the new line
                    i++;
                if (i < end)
                    out[o++] = L'\n';
            }
        }
        if (i < n) // the game's own line break
        {
            if (o + 3 >= max)
                return 0;
            out[o++] = s[i];
            if (s[i] == L'\r' && i + 1 < n && s[i + 1] == L'\n')
                out[o++] = s[++i];
            i++;
        }
    }
    out[o] = 0;
    return o;
}

// The game joins its messages from pieces in code: a name, a number, then a shared "." or ")".
// The pieces themselves are also used elsewhere, so they stay as they are and only the text that is
// about to be drawn or measured is tidied (nothing the game keeps or compares changes). Text without
// Japanese is left alone (returns 0).
//   "...X."            -> "...X\u3002"  (full stop after a Japanese character, or at the end of the text)
//   "\uFF0812)"        -> closing bracket in the same width as the opening one
//   "\uFF08... %40)"   -> "\uFF08... 40%\uFF09" (the game writes the percent sign before the number)
#define TIDY_MAX 2048
static int tidy_text(const WCHAR *s, int n, WCHAR *out)
{
    int i, o = 0, jp = 0, open = 0, half = 0; // open: full-width brackets, half: ASCII ones
    if (!s || n <= 0 || n > TIDY_MAX - 64)
        return 0;
    for (i = 0; i < n; i++)
        jp |= s[i] >= 0x3000 && s[i] < 0xFF61;
    if (!jp)
        return 0;
    for (i = 0; i < n; i++)
    {
        WCHAR c = s[i], next = i + 1 < n ? s[i + 1] : 0;
        if (o >= TIDY_MAX - 8)
            return 0;
        if (c == 0xFF08)
            open++;
        else if (c == 0xFF09 && open)
            open--;
        else if (c == L'(')
            half++;
        else if (c == L')')
        {
            if (half)
                half--;
            else if (open)
                open--, c = 0xFF09;
        }
        else if (c == L'%' && open)
        {
            int k = i + 1;
            while (k < n && s[k] >= L'0' && s[k] <= L'9')
                k++;
            if (k > i + 1 && k < i + 5 && k < n && (s[k] == L')' || s[k] == 0xFF09))
            {
                for (i++; i < k; i++)
                    out[o++] = s[i];
                i = k - 1; // the bracket comes next
            }
        }
        else if (c == L'.' && next != L'.' && (!o || out[o - 1] != L'.'))
        {
            int k = i + 1, wide = o && out[o - 1] >= 0x3000;
            while (k < n && s[k] == L' ')
                k++;
            if (k >= n || (wide && (next <= L' ' || next >= 0x80 || next == L'|')))
            {
                if (wide && wcschr(L"\u3002\uFF01\uFF1F", out[o - 1]))
                    continue; // already ended
                c = 0x3002;
            }
        }
        out[o++] = c;
    }
    out[o] = 0;
    return o;
}

static int WINAPI my_DrawTextW(HDC dc, LPCWSTR s, int n, LPRECT r, UINT fmt)
{
    WCHAR lines[2048], tidy[TIDY_MAX];
    int m;
    SelectClipRgn(dc, NULL);
    if (s && n > 0)
        n = (int)wcsnlen(s, n);
    if ((m = tidy_text(s, n, tidy)) > 0)
    {
        s = tidy;
        n = m;
    }
    if (s && n > 0 && r && (fmt & DT_WORDBREAK) && !(fmt & DT_SINGLELINE) &&
        (m = wrap_japanese(dc, s, n, r->right - r->left, lines, 2048)) > 0)
    {
        s = lines;
        n = m;
    }
#ifdef GF3JP_TEST
    test_text(dc, s, n, r, fmt);
#endif
    if (r && !(fmt & DT_CALCRECT))
    {
        // The Japanese font has no space above the letters (the English one has 2 or 3 pixels), so
        // text at the top of a box touched the frame. Move it down by one pixel.
        RECT q = *r;
        int h;
        OffsetRect(&q, 0, 1);
        h = g_realDrawTextW(dc, s, n, &q, fmt);
        return h;
    }
    return g_realDrawTextW(dc, s, n, r, fmt);
}

static BOOL WINAPI my_GetTextExtentPoint32W(HDC dc, LPCWSTR s, int n, LPSIZE sz)
{
    WCHAR tidy[TIDY_MAX];
    int m;
    if (s && n > 0)
        n = (int)wcsnlen(s, n);
    if ((m = tidy_text(s, n, tidy)) > 0)
        return g_realGTEP32W(dc, tidy, m, sz);
    return g_realGTEP32W(dc, s, n, sz);
}

// ---------------------------------------------------------------- fonts
typedef HFONT(WINAPI *CreateFontW_t)(int, int, int, int, int, DWORD, DWORD, DWORD, DWORD, DWORD, DWORD,
                                     DWORD, DWORD, LPCWSTR);
static CreateFontW_t g_realCreateFontW;
static int g_fontLogged;

static HFONT WINAPI my_CreateFontW(int h, int w, int esc, int ori, int weight, DWORD italic, DWORD under,
                                   DWORD strike, DWORD charset, DWORD outPrec, DWORD clipPrec, DWORD quality,
                                   DWORD pitch, LPCWSTR face)
{
    if (g_fontLogged < 8)
    {
        char a[64] = "";
        if (face)
            WideCharToMultiByte(CP_UTF8, 0, face, -1, a, sizeof a, NULL, NULL);
        jp_log("CreateFontW h=%d w=%d weight=%d charset=%lu face=%s\n", h, w, weight, charset, a);
        g_fontLogged++;
    }
    if (g_fontFace[0])
    {
        face = g_fontFace;
        charset = SHIFTJIS_CHARSET;
    }
    else if (face && !lstrcmpiW(face, L"MS Sans Serif"))
    {
        // "MS Sans Serif" borrows its kanji from another font, and there U+2026 and U+2014 come out as
        // solid bars. MS UI Gothic has them; these heights give the same line height and width.
        face = L"MS UI Gothic";
        charset = SHIFTJIS_CHARSET;
        h = h <= 14 ? 12 : h <= 18 ? 15 : h <= 22 ? 17 : h - 4;
    }
    // Bold kanji close up at the small sizes, so the small fonts are drawn in the normal weight.
    if (weight > 400 && h > 0 && h <= 13)
        weight = 400;
    if (g_sizeAdjust && h)
        h += h < 0 ? -g_sizeAdjust : g_sizeAdjust;
    return g_realCreateFontW(h, w, esc, ori, weight, italic, under, strike, charset, outPrec, clipPrec,
                             quality, pitch, face);
}

// ---------------------------------------------------------------- string table
// geneforge3_jp_strtab.tsv (UTF-8, tab separated): id, english, japanese.
typedef int(WINAPI *LoadStringW_t)(HINSTANCE, UINT, LPWSTR, int);
static LoadStringW_t g_realLoadStringW;
typedef struct
{
    UINT id;
    WCHAR *text;
} StrTab;
static StrTab *g_strtab;
static int g_strtabCount;

static int cmp_strtab(const void *a, const void *b)
{
    UINT x = ((const StrTab *)a)->id, y = ((const StrTab *)b)->id;
    return x < y ? -1 : x > y;
}

static const WCHAR *strtab_get(UINT id)
{
    int lo = 0, hi = g_strtabCount;
    while (lo < hi)
    {
        int mid = (lo + hi) / 2;
        if (g_strtab[mid].id < id)
            lo = mid + 1;
        else
            hi = mid;
    }
    return lo < g_strtabCount && g_strtab[lo].id == id ? g_strtab[lo].text : NULL;
}

static int WINAPI my_LoadStringW(HINSTANCE inst, UINT id, LPWSTR buf, int max)
{
    const WCHAR *t = strtab_get(id);
    int n;
    InterlockedExchange(&g_nextAcpIsGame, 1); // the game converts the result with CP_ACP next
    if (!t)
        return g_realLoadStringW(inst, id, buf, max);
    n = (int)wcslen(t);
    if (max == 0)
    {
        *(const WCHAR **)buf = t; // read-only pointer, as LoadStringW does with cchBufferMax 0
        return n;
    }
    if (max < 1)
        return 0;
    if (n >= max)
        n = max - 1;
    memcpy(buf, t, n * sizeof(WCHAR));
    buf[n] = 0;
    return n;
}

static void load_string_table(const char *dir)
{
    char path[MAX_PATH], *buf, *line, *next;
    DWORD size;
    int cap = 0, skipped = 0;
    _snprintf(path, sizeof path, "%s\\geneforge3_jp_strtab.tsv", dir);
    buf = (char *)read_all(path, &size);
    if (!buf)
    {
        jp_log("no %s (string table stays English)\n", path);
        return;
    }
    buf = (char *)realloc(buf, size + 1);
    buf[size] = 0;
    for (line = buf; line && *line; line = next)
    {
        char *col[3] = {0}, *p;
        int c = 0, wn;
        next = strchr(line, '\n');
        if (next)
            *next++ = 0;
        if ((p = strchr(line, '\r')) != NULL)
            *p = 0;
        col[0] = line;
        for (p = line; *p && c < 2; p++)
            if (*p == '\t')
            {
                *p = 0;
                col[++c] = p + 1;
            }
        if (c < 2 || !col[2][0] || !(col[0][0] >= '0' && col[0][0] <= '9'))
            continue;
        unescape(col[2]);
        wn = MultiByteToWideChar(CP_UTF8, 0, col[2], -1, NULL, 0);
        if (wn <= 0)
        {
            skipped++;
            continue;
        }
        if (g_strtabCount == cap)
        {
            cap = cap ? cap * 2 : 1024;
            g_strtab = (StrTab *)realloc(g_strtab, cap * sizeof(StrTab));
        }
        g_strtab[g_strtabCount].id = (UINT)strtoul(col[0], NULL, 10);
        g_strtab[g_strtabCount].text = (WCHAR *)malloc(wn * sizeof(WCHAR));
        MultiByteToWideChar(CP_UTF8, 0, col[2], -1, g_strtab[g_strtabCount].text, wn);
        g_strtabCount++;
    }
    free(buf);
    qsort(g_strtab, g_strtabCount, sizeof(StrTab), cmp_strtab);
    jp_log("string table: %d translated, %d skipped\n", g_strtabCount, skipped);
}

// ---------------------------------------------------------------- script token estimate
// Before tokenizing a script, the game  estimates the token count to size the token array.
// It counts every byte that is not a digit, letter, '_' or blank as its own token -- also
// inside string literals -- so Japanese adds 2 per character, a long dialogue file overflows
// the count, the allocation fails and the CRT aborts ("Runtime Error!" while loading
// dialogue scripts). A literal is still one token, so classify bytes >= 0x80 like letters.
//   tok_class : cmp al,30h / jl tok_other / cmp al,39h / jg tok_other -> jmp tok_class_stub
// (the DLL finds these places with src_hooks.c, so other builds of the game work too)
#define GF_TOKCLASS g_hv[HV_TOK_CLASS]
#define GF_TOK_DIGIT g_hv[HV_TOK_DIGIT]
#define GF_TOK_OTHER g_hv[HV_TOK_OTHER]
#define GF_TOK_LETTER g_hv[HV_TOK_LETTER]
static const BYTE kTokClassOrig[8] = {0x3C, 0x30, 0x7C, 0x0B, 0x3C, 0x39, 0x7F, 0x07};
static DWORD g_tokDigit, g_tokOther, g_tokLetter;

__declspec(naked) static void tok_class_stub(void)
{
    __asm {
        test al, al
        js letter
        cmp al, 0x30
        jl other
        cmp al, 0x39
        jg other
        jmp dword ptr [g_tokDigit]
    other:
        jmp dword ptr [g_tokOther]
    letter:
        jmp dword ptr [g_tokLetter]
    }
}

static void install_token_estimate_fix(void)
{
    BYTE *p = (BYTE *)VA(GF_TOKCLASS);
    DWORD old;
    if (memcmp(p, kTokClassOrig, sizeof kTokClassOrig) != 0)
    {
        jp_log("token estimate fix skipped: unexpected bytes at %06x\n", GF_TOKCLASS);
        return;
    }
    g_tokDigit = (DWORD)VA(GF_TOK_DIGIT);
    g_tokOther = (DWORD)VA(GF_TOK_OTHER);
    g_tokLetter = (DWORD)VA(GF_TOK_LETTER);
    VirtualProtect(p, 8, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9;
    *(DWORD *)(p + 1) = (DWORD)tok_class_stub - (DWORD)(p + 5);
    p[5] = p[6] = p[7] = 0x90;
    VirtualProtect(p, 8, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 8);
    jp_log("token estimate fix installed\n");
}

// ---------------------------------------------------------------- resolution at startup
// With "Don't Change Resolution" (also "Don't Change" / "Never Change" in the start-up question) the
// game only runs when the desktop is exactly 16-bit colour and at least 800x600; otherwise it shows
// "Geneforge 3 requires the monitor to be set to exactly 16 Bit color ..." and quits, every time, and
// the setting can no longer be changed in the game. Today's desktops are 32-bit, so in that case the
// game is sent down the "Change Resolution" path instead (the setting is changed to it as well).
//   res_keep : lea edx,[ebp-14h] / push edx / call [GetDesktopWindow]   -> jmp res_keep_stub
//   res_keep_back : the instruction after that call; res_done : "Change" path
#define GF_RES_SETTING g_hv[HV_RES_SETTING] /* word: 0 ask, 1 change, 2 don't change */
#define GF_RES_KEEP g_hv[HV_RES_KEEP]
#define GF_RES_KEEP_BACK g_hv[HV_RES_KEEP_BACK]
#define GF_RES_DONE g_hv[HV_RES_DONE]
static const BYTE kResKeepOrig[6] = {0x8D, 0x55, 0xEC, 0x52, 0xFF, 0x15};
static DWORD g_resKeepBack, g_resDone, g_resOk;
static HWND(WINAPI *g_getDesktopWindow)(void) = GetDesktopWindow;

static void __cdecl check_desktop_mode(void)
{
    HDC dc = GetDC(NULL);
    int bpp = GetDeviceCaps(dc, BITSPIXEL);
    RECT r;
    ReleaseDC(NULL, dc);
    GetWindowRect(GetDesktopWindow(), &r);
    g_resOk = bpp == 16 && r.right - r.left >= 800 && r.bottom - r.top >= 600;
    if (!g_resOk)
    {
        jp_log("\"Don't Change Resolution\" needs a 16-bit desktop of 800x600 or more (this one: %d bit, %dx%d): "
               "the resolution is changed instead\n", bpp, (int)(r.right - r.left), (int)(r.bottom - r.top));
        if (*(short *)VA(GF_RES_SETTING) == 2)
            *(short *)VA(GF_RES_SETTING) = 1;
    }
}

__declspec(naked) static void res_keep_stub(void)
{
    __asm {
        pushad
        call check_desktop_mode
        popad
        cmp g_resOk, 0
        je change
        lea edx, [ebp - 0x14]
        push edx
        call dword ptr [g_getDesktopWindow]
        jmp dword ptr [g_resKeepBack]
    change:
        jmp dword ptr [g_resDone]
    }
}

static void install_resolution_fix(void)
{
    BYTE *p = (BYTE *)VA(GF_RES_KEEP);
    DWORD old;
    if (memcmp(p, kResKeepOrig, sizeof kResKeepOrig) != 0)
    {
        jp_log("resolution fix skipped: unexpected bytes at %06x\n", GF_RES_KEEP);
        return;
    }
    g_resKeepBack = (DWORD)VA(GF_RES_KEEP_BACK);
    g_resDone = (DWORD)VA(GF_RES_DONE);
    VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9;
    *(DWORD *)(p + 1) = (DWORD)res_keep_stub - (DWORD)(p + 5);
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    jp_log("resolution fix installed\n");
}


static void install_sprintf_hook(void)
{
    BYTE *p = (BYTE *)VA(g_hv[HV_SPRINTF]);
    DWORD old;
    VirtualProtect(p, 5, PAGE_EXECUTE_READWRITE, &old);
    p[0] = 0xE9;
    *(DWORD *)(p + 1) = (DWORD)my_sprintf - (DWORD)(p + 5);
    VirtualProtect(p, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), p, 5);
    jp_log("sprintf replaced (positional formats, message line cut)\n");
}

// ---------------------------------------------------------------- dialogs
// geneforge3_jp_dialogs.tsv (UTF-8): english, japanese. Used for the start-up dialogs
// (resolution question, error messages) and message boxes.
typedef struct { WCHAR *en, *ja; } DlgText;
static DlgText g_dlg[32];
static int g_dlgCount;
static DLGPROC g_dlgProc;
typedef INT_PTR(WINAPI *DialogBoxParamW_t)(HINSTANCE, LPCWSTR, HWND, DLGPROC, LPARAM);
typedef int(WINAPI *MessageBoxW_t)(HWND, LPCWSTR, LPCWSTR, UINT);
static DialogBoxParamW_t g_realDialogBox;
static MessageBoxW_t g_realMessageBox;

static WCHAR *utf8_dup(const char *s)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    WCHAR *w = (WCHAR *)malloc((n + 1) * sizeof(WCHAR));
    MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    w[n] = 0;
    return w;
}
static void load_dialogs(const char *dir)
{
    char path[MAX_PATH], *buf, *line, *next, *tab;
    DWORD size;
    _snprintf(path, sizeof path, "%s\\geneforge3_jp_dialogs.tsv", dir);
    buf = (char *)read_all(path, &size);
    if (!buf)
        return;
    buf = (char *)realloc(buf, size + 1);
    buf[size] = 0;
    for (line = buf; line && *line; line = next)
    {
        next = strpbrk(line, "\r\n");
        while (next && (*next == '\r' || *next == '\n'))
            *next++ = 0;
        if (!(tab = strchr(line, '\t')) || g_dlgCount == 32)
            continue;
        *tab = 0;
        g_dlg[g_dlgCount].en = utf8_dup(line);
        g_dlg[g_dlgCount++].ja = utf8_dup(tab + 1);
    }
    free(buf);
    jp_log("dialog texts: %d\n", g_dlgCount);
}
static const WCHAR *dlg_text(const WCHAR *s)
{
    int i;
    for (i = 0; s && i < g_dlgCount; i++)
        if (wcscmp(s, g_dlg[i].en) == 0)
            return g_dlg[i].ja;
    return s;
}
static BOOL CALLBACK dlg_child(HWND h, LPARAM l)
{
    WCHAR w[1024];
    const WCHAR *t;
    if (GetWindowTextW(h, w, 1024) && (t = dlg_text(w)) != w)
        SetWindowTextW(h, t);
    return TRUE;
}
static INT_PTR CALLBACK my_dlgproc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_INITDIALOG)
        EnumChildWindows(h, dlg_child, 0);
    return g_dlgProc(h, m, w, l);
}
static INT_PTR WINAPI my_DialogBoxParamW(HINSTANCE inst, LPCWSTR tpl, HWND owner, DLGPROC proc, LPARAM lp)
{
    g_dlgProc = proc;
    return g_realDialogBox(inst, tpl, owner, my_dlgproc, lp);
}
static int WINAPI my_MessageBoxW(HWND h, LPCWSTR t, LPCWSTR c, UINT f)
{
    return g_realMessageBox(h, dlg_text(t), dlg_text(c), f);
}

#ifdef GF3JP_TEST
#include "test.c"
#endif

// ---------------------------------------------------------------- start-up
static void install_text_hooks(void)
{
    g_realMB2WC = (MB2WC_t)patch_iat("kernel32.dll", "MultiByteToWideChar", (void *)my_MultiByteToWideChar);
    g_realWC2MB = (WC2MB_t)patch_iat("kernel32.dll", "WideCharToMultiByte", (void *)my_WideCharToMultiByte);
    g_realDrawTextW = (DrawTextW_t)patch_iat("user32.dll", "DrawTextW", (void *)my_DrawTextW);
    g_realGTEP32W = (GetTextExtentPoint32W_t)patch_iat("gdi32.dll", "GetTextExtentPoint32W", (void *)my_GetTextExtentPoint32W);
    g_realMoveToEx = (MoveToEx_t)patch_iat("gdi32.dll", "MoveToEx", (void *)my_MoveToEx);
    if (!g_realMoveToEx)
        g_realMoveToEx = MoveToEx;
    g_realCreateFontW = (CreateFontW_t)patch_iat("gdi32.dll", "CreateFontW", (void *)my_CreateFontW);
    g_realLoadStringW = (LoadStringW_t)patch_iat("user32.dll", "LoadStringW", (void *)my_LoadStringW);
    jp_log("hooks: MultiByteToWideChar %s, WideCharToMultiByte %s, DrawTextW %s, GetTextExtentPoint32W %s, "
           "CreateFontW %s, LoadStringW %s\n",
           g_realMB2WC ? "ok" : "MISSING", g_realWC2MB ? "ok" : "MISSING", g_realDrawTextW ? "ok" : "MISSING",
           g_realGTEP32W ? "ok" : "MISSING", g_realCreateFontW ? "ok" : "MISSING", g_realLoadStringW ? "ok" : "MISSING");
    g_realDialogBox = (DialogBoxParamW_t)patch_iat("user32.dll", "DialogBoxParamW", (void *)my_DialogBoxParamW);
    g_realMessageBox = (MessageBoxW_t)patch_iat("user32.dll", "MessageBoxW", (void *)my_MessageBoxW);
    if (!g_realMB2WC)
        g_realMB2WC = MultiByteToWideChar;
    if (!g_realWC2MB)
        g_realWC2MB = WideCharToMultiByte;
    if (!g_realDrawTextW)
        g_realDrawTextW = DrawTextW;
    if (!g_realGTEP32W)
        g_realGTEP32W = GetTextExtentPoint32W;
    if (!g_realCreateFontW)
        g_realCreateFontW = CreateFontW;
    if (!g_realLoadStringW)
        g_realLoadStringW = LoadStringW;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID reserved)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        char dir[MAX_PATH], data[MAX_PATH], path[MAX_PATH], *p;
        DWORD attr;
        DisableThreadLibraryCalls(inst);
        GetModuleFileNameA(inst, dir, MAX_PATH);
        p = strrchr(dir, '\\');
        if (p)
            *p = 0;
        _snprintf(data, sizeof data, "%s\\geneforge3_jp", dir);
        attr = GetFileAttributesA(data);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY))
            lstrcpynA(data, dir, MAX_PATH);
        _snprintf(path, sizeof path, "%s\\geneforge3_jp.log", data);
        g_log = fopen(path, "w");
        load_config(data);
        g_base = (BYTE *)GetModuleHandleA(NULL);
#ifdef GF3JP_TEST
        test_init(data);
#endif
        {
            char face[128] = "(game)";
            if (g_fontFace[0])
                WideCharToMultiByte(CP_UTF8, 0, g_fontFace, -1, face, sizeof face, NULL, NULL);
            jp_log("Geneforge 3 JP hook loaded. base=%p face=%s size_adjust=%d\n", g_base, face, g_sizeAdjust);
        }
        if (!resolve_hooks("Geneforge 3.exe"))
        {
            jp_log("this Geneforge 3.exe is not supported: Japanese is turned off and the game runs unchanged\n");
            return TRUE;
        }
        g_widthFn = (DWORD)VA(g_hv[HV_TEXT_WIDTH]);
        g_widthEnd = (DWORD)VA(g_hv[HV_WIDTH_END]);
        g_drawFn = (DWORD)VA(g_hv[HV_TEXT_DRAW]);
        g_drawEnd = (DWORD)VA(g_hv[HV_DRAW_END]);
        install_text_hooks();
        install_token_estimate_fix();
        install_resolution_fix();
        load_string_table(data);
        load_dialogs(data);
        load_exe_strings(data);
        prepare_redirects(dir, data);
    }
    return TRUE;
}
