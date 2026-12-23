/* 試験版だけ（GF3JP_TEST）。偽の DirectDraw / DirectInput で動かし、利用者の画面・マウスには触れない。
 *  - 窓の名前は「GF3JP-TEST <pid>」
 *  - セーブは環境変数 GF3JP_DOCS のフォルダへ
 *  - geneforge3_jp\cmd.txt の命令: shot 名前 / click x y / rclick x y / move x y / key DIK / down DIK / up DIK / wait ms / dshot 名前 / dclick id
 *  - 描いた文字は geneforge3_jp\drawn.txt（範囲からのはみ出しは OVER）
 */
typedef struct { DWORD sz, fl, cc, bits, r, g, b, a; } PF;
typedef struct { DWORD lo, hi; } CK;
typedef struct { DWORD sz, fl, h, w; LONG pitch; DWORD back, refresh, alpha, res; void *p; CK a, b, c, src; PF pf; DWORD caps; } SD;
typedef struct Surf { void **vt; LONG ref; int w, h, pitch, prim; BYTE *bits; HDC dc; HBITMAP bm; CK ck; } Surf;
typedef struct { void **vt; int kind; } Obj;
static char t_dir[MAX_PATH], t_title[64], t_shot[MAX_PATH];
static HWND t_hwnd;
static Surf *t_prim;
static int t_w = 800, t_h = 600;
static volatile LONG t_blts;
static BYTE t_key[256], t_btn[4];
static volatile int t_mx = 400, t_my = 300, t_mset;
static CRITICAL_SECTION t_cs;

static HRESULT __stdcall k0(void *t) { return 0; }
static HRESULT __stdcall k1(void *t, void *a) { return 0; }
static HRESULT __stdcall k2(void *t, void *a, void *b) { return 0; }
static HRESULT __stdcall k3(void *t, void *a, void *b, void *c) { return 0; }
static HRESULT __stdcall k4(void *t, void *a, void *b, void *c, void *d) { return 0; }
static HRESULT __stdcall k5(void *t, void *a, void *b, void *c, void *d, void *e) { return 0; }
static ULONG __stdcall r1(void *t) { return 1; }
static HRESULT __stdcall qi(void *t, void *i, void **o) { *o = t; return 0; }
static void pf565(PF *p) { memset(p, 0, 32); p->sz = 32; p->fl = 0x40; p->bits = 16; p->r = 0xF800; p->g = 0x7E0; p->b = 0x1F; }
static void **t_sv;
static Surf *mk(int w, int h, int prim)
{
    struct { BITMAPINFOHEADER h; DWORD m[3]; } bi = {0};
    Surf *s = (Surf *)calloc(1, sizeof *s);
    s->vt = t_sv, s->ref = 1, s->w = w, s->h = h, s->pitch = (w * 2 + 3) & ~3, s->prim = prim;
    bi.h.biSize = 40, bi.h.biWidth = w, bi.h.biHeight = -h, bi.h.biPlanes = 1, bi.h.biBitCount = 16, bi.h.biCompression = BI_BITFIELDS;
    bi.m[0] = 0xF800, bi.m[1] = 0x7E0, bi.m[2] = 0x1F;
    s->dc = CreateCompatibleDC(0);
    s->bm = CreateDIBSection(s->dc, (BITMAPINFO *)&bi, 0, (void **)&s->bits, 0, 0);
    if (!s->bm) jp_log("test: surface %dx%d failed\n", w, h);
    SelectObject(s->dc, s->bm);
    return s;
}
static ULONG __stdcall s_rel(Surf *s)
{
    if (--s->ref > 0) return s->ref;
    if (!s->prim) { DeleteDC(s->dc); DeleteObject(s->bm); free(s); }
    return 0;
}
static HRESULT __stdcall s_blt(Surf *d, RECT *dr, Surf *s, RECT *sr, DWORD fl, DWORD *fx)
{
    RECT D = {0, 0, d->w, d->h}, S; int x, y, dw, dh, sw, sh;
    GdiFlush();
    if (dr) D = *dr;
    dw = D.right - D.left, dh = D.bottom - D.top;
    EnterCriticalSection(&t_cs);
    if (fl & 0x400) {
        WORD c = fx ? (WORD)fx[20] : 0;
        for (y = max(D.top, 0); y < min(D.bottom, d->h); y++) for (x = max(D.left, 0); x < min(D.right, d->w); x++) ((WORD *)(d->bits + y * d->pitch))[x] = c;
    } else if (s) {
        SetRect(&S, 0, 0, s->w, s->h); if (sr) S = *sr;
        sw = S.right - S.left, sh = S.bottom - S.top;
        if (dw > 0 && dh > 0 && sw > 0 && sh > 0)
            for (y = 0; y < dh; y++) {
                int sy = S.top + y * sh / dh, dy = D.top + y; WORD *sp, *dp;
                if (dy < 0 || dy >= d->h || sy < 0 || sy >= s->h) continue;
                sp = (WORD *)(s->bits + sy * s->pitch), dp = (WORD *)(d->bits + dy * d->pitch);
                for (x = 0; x < dw; x++) {
                    int sx = S.left + (sw == dw ? x : x * sw / dw), dx = D.left + x;
                    if (dx < 0 || dx >= d->w || sx < 0 || sx >= s->w) continue;
                    if ((fl & 0x8000) && sp[sx] >= (WORD)s->ck.lo && sp[sx] <= (WORD)s->ck.hi) continue;
                    dp[dx] = sp[sx];
                }
            }
    }
    LeaveCriticalSection(&t_cs);
    if (d->prim) InterlockedIncrement(&t_blts);
    return 0;
}
static HRESULT __stdcall s_fast(Surf *d, DWORD x, DWORD y, Surf *s, RECT *sr, DWORD tr)
{ RECT D, S = {0, 0, s->w, s->h}; if (sr) S = *sr; SetRect(&D, x, y, x + S.right - S.left, y + S.bottom - S.top); return s_blt(d, &D, s, &S, tr & 1 ? 0x8000 : 0, 0); }
static HRESULT __stdcall s_gck(Surf *s, DWORD f, CK *k) { *k = s->ck; return 0; }
static HRESULT __stdcall s_sck(Surf *s, DWORD f, CK *k) { if (k) s->ck = *k; return 0; }
static HRESULT __stdcall s_getdc(Surf *s, HDC *o) { *o = s->dc; return 0; }
static HRESULT __stdcall s_pf(Surf *s, PF *p) { pf565(p); return 0; }
static HRESULT __stdcall s_desc(Surf *s, SD *d) { DWORD z = d->sz; memset(d, 0, z); d->sz = z; d->fl = 0x100f; d->w = s->w; d->h = s->h; d->pitch = s->pitch; pf565(&d->pf); d->caps = s->prim ? 0x200 : 0x840; return 0; }
static HRESULT __stdcall s_lock(Surf *s, RECT *r, SD *d, DWORD f, HANDLE e) { GdiFlush(); s_desc(s, d); d->p = s->bits + (r ? r->top * s->pitch + r->left * 2 : 0); return 0; }
static HRESULT __stdcall s_reldc(Surf *s, HDC d) { GdiFlush(); return 0; }
static void *t_svt[] = {qi, r1, s_rel, k1, k1, s_blt, k3, s_fast, k2, k2, k3, k2, k2, k1, k1, k1, s_gck, s_getdc, k1, k2, k1, s_pf, s_desc, k2, k0, s_lock, s_reldc, k0, k1, s_sck, k2, k1, k1, k5, k1, k2};
static HRESULT __stdcall d_surf(Obj *o, SD *d, Surf **out, void *u)
{ int p = (d->caps & 0x200) != 0; *out = mk(p ? t_w : d->w, p ? t_h : d->h, p); if (p) t_prim = *out; return 0; }
static HRESULT __stdcall d_mode(Obj *o, DWORD w, DWORD h, DWORD b) { jp_log("test: SetDisplayMode %lux%lux%lu\n", w, h, b); t_w = w, t_h = h; return 0; }
static HRESULT __stdcall d_clip(Obj *o, DWORD f, Obj **c, void *u);
static void *t_cv[] = {qi, r1, r1, k3, k1, k2, k1, k2, k2};
static Obj t_clip = {t_cv};
static HRESULT __stdcall d_clip(Obj *o, DWORD f, Obj **c, void *u) { *c = &t_clip; return 0; }
static void *t_dv[] = {qi, r1, r1, k0, d_clip, k4, d_surf, k2, k4, k4, k0, k2, s_desc, k2, k1, k1, k1, k1, k1, k0, k2, d_mode, k2};
static Obj t_dd = {t_dv};
static HRESULT WINAPI f_ddc(void *g, Obj **o, void *u) { t_sv = t_svt; *o = &t_dd; return 0; }

static HRESULT __stdcall i_state(Obj *o, DWORD n, BYTE *p)
{
    memset(p, 0, n);
    if (o->kind) memcpy(p, t_key, min(n, 256));
    else {
        if (t_mset) { *(int *)VA(0x48e03c) = t_mx; *(int *)VA(0x48e120) = t_my; t_mset = 0; }
        memcpy(p + 12, t_btn, min(n - 12, 4));
    }
    return 0;
}
static HRESULT __stdcall i_data(Obj *o, DWORD c, void *d, DWORD *n, DWORD f) { if (n) *n = 0; return 0; }
static void *t_iv[] = {qi, r1, r1, k1, k3, k2, k2, k0, k0, i_state, i_data, k1, k1, k2, k2, k2, k2, k4};
static Obj t_kb = {t_iv, 1}, t_ms = {t_iv, 0};
static HRESULT __stdcall i_dev(Obj *o, const GUID *g, Obj **out, void *u) { *out = (g->Data1 & 0xff) == 0x61 ? &t_kb : &t_ms; return 0; }
static void *t_div[] = {qi, r1, r1, i_dev, k4, k1, k2, k2};
static Obj t_di = {t_div};
static HRESULT WINAPI f_dic(HINSTANCE i, DWORD v, Obj **o, void *u) { *o = &t_di; return 0; }

static HWND WINAPI f_cw(DWORD ex, LPCWSTR c, LPCWSTR n, DWORD st, int x, int y, int w, int h, HWND p, HMENU m, HINSTANCE i, LPVOID l)
{
    t_hwnd = CreateWindowExW(ex | WS_EX_NOACTIVATE, c, n, st, x, y, w, h, p, m, i, l);
    SetWindowTextA(t_hwnd, t_title);
    jp_log("test: window '%s' %p\n", t_title, t_hwnd);
    return t_hwnd;
}
static HRESULT WINAPI f_folder(HWND h, int c, HANDLE t, DWORD f, LPWSTR out) { GetEnvironmentVariableW(L"GF3JP_DOCS", out, MAX_PATH); return 0; }
static HRESULT WINAPI f_loc(HWND h, int c, HANDLE t, DWORD f, void **idl) { *idl = 0; return E_FAIL; }

/* 描いた文字の記録 */
static DWORD t_seen[1 << 16];
static void test_text(HDC dc, LPCWSTR s, int n, LPRECT r, UINT fmt)
{
    static FILE *f; char u[4096]; DWORD h = 2166136261u; int i, k, over = 0; RECT c = *r;
    if (!s || n <= 0 || n > 1000) return;
    if (fmt & 0x400) { }
    for (i = 0; i < n; i++) h = (h ^ s[i]) * 16777619u;
    h = (h ^ (r->right - r->left)) * 16777619u;
    if (t_seen[h >> 16] == h) return;
    t_seen[h >> 16] = h;
    DrawTextW(dc, s, n, &c, (fmt | 0x400) & ~0x100);
    if (fmt & DT_WORDBREAK) over = c.bottom > r->bottom || c.right > r->right;
    else over = c.right - c.left > r->right - r->left;
    k = WideCharToMultiByte(CP_UTF8, 0, s, n, u, sizeof u - 1, 0, 0); u[k] = 0;
    for (i = 0; i < k; i++) if (u[i] == '\r' || u[i] == '\n' || u[i] == '\t') u[i] = '|';
    if (!f) { char p[MAX_PATH]; sprintf(p, "%s\\drawn.txt", t_dir); f = fopen(p, "ab"); }
    if (f) { fprintf(f, "%s\t%ld,%ld,%ld,%ld\t%dx%d\t%x\t%s\n", over ? "OVER" : "ok", r->left, r->top, r->right, r->bottom, (int)(c.right - c.left), (int)(c.bottom - c.top), fmt, u); fflush(f); }
}

static void save_dc(HDC src, int w, int h, const char *name)
{
    BITMAPINFO bi = {0}; void *bits; HDC m = CreateCompatibleDC(0); HBITMAP b; BITMAPFILEHEADER fh = {0}; FILE *f; char p[MAX_PATH];
    bi.bmiHeader.biSize = 40; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = h; bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 24;
    b = CreateDIBSection(m, &bi, 0, &bits, 0, 0); SelectObject(m, b);
    EnterCriticalSection(&t_cs); BitBlt(m, 0, 0, w, h, src, 0, 0, SRCCOPY); GdiFlush(); LeaveCriticalSection(&t_cs);
    sprintf(p, "%s\\capture", t_dir); CreateDirectoryA(p, 0); sprintf(p, "%s\\capture\\%s.bmp", t_dir, name);
    if ((f = fopen(p, "wb"))) { int sz = ((w * 3 + 3) & ~3) * h; fh.bfType = 0x4d42; fh.bfOffBits = 54; fh.bfSize = 54 + sz; fwrite(&fh, 14, 1, f); fwrite(&bi, 40, 1, f); fwrite(bits, 1, sz, f); fclose(f); }
    DeleteDC(m); DeleteObject(b);
}
static HWND t_dlgw;
static BOOL CALLBACK ew(HWND h, LPARAM l) { DWORD p; char c[40]; GetWindowThreadProcessId(h, &p); GetClassNameA(h, c, 40); if (p == GetCurrentProcessId() && !strcmp(c, "#32770") && IsWindowVisible(h)) t_dlgw = h; return TRUE; }
static DWORD WINAPI t_thread(LPVOID d)
{
    char p[MAX_PATH], q[MAX_PATH], l[300]; HDESK dk = OpenInputDesktop(0, 0, 0); (void)dk;
    sprintf(p, "%s\\cmd.txt", t_dir); sprintf(q, "%s\\cmd.done", t_dir);
    for (;;) {
        FILE *f; Sleep(30);
        if (GetFileAttributesA(p) == INVALID_FILE_ATTRIBUTES || !(f = fopen(p, "r"))) continue;
        while (fgets(l, sizeof l, f)) {
            char c[32] = "", a[128] = ""; int n = 0, b = 0; sscanf(l, "%31s %127s %d", c, a, &n);
            if (!strcmp(c, "shot")) { if (t_prim) save_dc(t_prim->dc, t_w, t_h, a); }
            else if (!strcmp(c, "move")) { t_mx = atoi(a), t_my = n, t_mset = 1; Sleep(60); }
            else if (!strcmp(c, "click") || !strcmp(c, "rclick")) { b = c[0] == 'r'; t_mx = atoi(a), t_my = n, t_mset = 1; Sleep(90); t_btn[b] = 0x80; Sleep(110); t_btn[b] = 0; Sleep(90); }
            else if (!strcmp(c, "key")) { int v = strtol(a, 0, 0) & 255; t_key[v] = 0x80; Sleep(n ? n : 110); t_key[v] = 0; Sleep(90); }
            else if (!strcmp(c, "down")) t_key[strtol(a, 0, 0) & 255] = 0x80;
            else if (!strcmp(c, "up")) t_key[strtol(a, 0, 0) & 255] = 0;
            else if (!strcmp(c, "poke")) *(short *)VA(strtoul(a, 0, 0)) = (short)n;
            else if (!strcmp(c, "wait")) Sleep(atoi(a));
            else if (!strcmp(c, "dshot") || !strcmp(c, "dclick")) {
                t_dlgw = 0; EnumWindows(ew, 0);
                if (!t_dlgw) jp_log("test: no dialog\n");
                else if (c[1] == 'c') PostMessageA(t_dlgw, WM_COMMAND, atoi(a), 0);
                else { RECT r; HDC s = GetDC(0), m = CreateCompatibleDC(s); HBITMAP bm; GetWindowRect(t_dlgw, &r); bm = CreateCompatibleBitmap(s, r.right - r.left, r.bottom - r.top); SelectObject(m, bm); PrintWindow(t_dlgw, m, 0); save_dc(m, r.right - r.left, r.bottom - r.top, a); DeleteDC(m); DeleteObject(bm); ReleaseDC(0, s); }
            }
        }
        fclose(f); DeleteFileA(p); if ((f = fopen(q, "w"))) { fprintf(f, "%ld", t_blts); fclose(f); }
    }
}
static LONG WINAPI t_veh(EXCEPTION_POINTERS *e)
{
    static int n; DWORD c = e->ExceptionRecord->ExceptionCode, *sp = (DWORD *)e->ContextRecord->Esp; int i;
    if ((c == 0xC0000005 || c == 0xC0000094) && n++ < 5) {
        jp_log("EXC %lx at %lx (exe %lx)\n", c, e->ContextRecord->Eip, e->ContextRecord->Eip - (DWORD)g_base + 0x400000);
        for (i = 0; i < 300; i++) if (!IsBadReadPtr(sp + i, 4) && sp[i] > (DWORD)g_base + 0x1000 && sp[i] < (DWORD)g_base + 0x72000) jp_log("  sp+%x %lx\n", i * 4, sp[i] - (DWORD)g_base + 0x400000);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
static void test_init(const char *dir)
{
    strcpy(t_dir, dir); sprintf(t_title, "GF3JP-TEST %lu", GetCurrentProcessId());
    InitializeCriticalSection(&t_cs);
    AddVectoredExceptionHandler(1, t_veh);
    patch_iat("ddraw.dll", "DirectDrawCreate", f_ddc);
    patch_iat("dinput.dll", "DirectInputCreateW", f_dic);
    patch_iat("user32.dll", "CreateWindowExW", f_cw);
    if (GetEnvironmentVariableW(L"GF3JP_DOCS", 0, 0)) { patch_iat("shell32.dll", "SHGetFolderPathW", f_folder); patch_iat("shell32.dll", "SHGetFolderLocation", f_loc); }
    CreateThread(0, 0, t_thread, 0, 0, 0);
}
