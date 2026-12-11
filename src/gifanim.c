#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gifanim.h"
#include "gifinfo.h"

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#else
    #include <dirent.h>
#endif

#define FADE_IN       0.3
#define FADE_OUT      0.5
#define SHADOW        12                       // sombra suave alrededor (píxeles)
#define MAX_GIFS      32
#define MAX_FRAMES    2000
#define MAX_MEMORY    (100.0 * 1024 * 1024)    // descomprimido: más que esto no se carga
#define PATH_MAX_LEN  1024

static const EntiaHost *host;
static char  folder[PATH_MAX_LEN];
static int   sizePercent = 50;
static bool  hideOnActivity = false;
static int   canvasX, canvasY, canvasW = 800, canvasH = 600;

// ---------- Archivos (rutas UTF-8, también con tildes en Windows) ----------

static FILE *OpenUtf8File(const char *path, const char *mode)
{
#if defined(_WIN32)
    wchar_t wpath[PATH_MAX_LEN], wmode[8];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, PATH_MAX_LEN)) return NULL;
    if (!MultiByteToWideChar(CP_UTF8, 0, mode, -1, wmode, 8)) return NULL;
    return _wfopen(wpath, wmode);
#else
    return fopen(path, mode);
#endif
}

static char names[MAX_GIFS][128];   // los .gif de la carpeta (por orden alfabético)
static int  nameCount = 0, nextName = 0;

static int CompareNames(const void *a, const void *b) { return strcmp(a, b); }

static void ListGifs(void)
{
    nameCount = nextName = 0;
#if defined(_WIN32)
    char    pattern[PATH_MAX_LEN];
    wchar_t wpattern[PATH_MAX_LEN];
    snprintf(pattern, sizeof pattern, "%s*.gif", folder);
    if (!MultiByteToWideChar(CP_UTF8, 0, pattern, -1, wpattern, PATH_MAX_LEN)) return;
    WIN32_FIND_DATAW found;
    HANDLE h = FindFirstFileW(wpattern, &found);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (nameCount < MAX_GIFS &&
            WideCharToMultiByte(CP_UTF8, 0, found.cFileName, -1, names[nameCount], 128, NULL, NULL) > 0)
            nameCount++;
    } while (FindNextFileW(h, &found));
    FindClose(h);
#else
    DIR *dir = opendir(folder);
    if (dir == NULL) return;
    for (struct dirent *e = readdir(dir); e != NULL; e = readdir(dir)) {
        size_t n = strlen(e->d_name);
        if (n > 4 && n < 128 && strcmp(e->d_name + n - 4, ".gif") == 0 && nameCount < MAX_GIFS)
            memcpy(names[nameCount++], e->d_name, n + 1);
    }
    closedir(dir);
#endif
    qsort(names, (size_t)nameCount, sizeof names[0], CompareNames);
}

// Uno que no vale se quita de la lista (para no reintentarlo)
static void RemoveName(const char *name)
{
    for (int i = 0; i < nameCount; i++)
        if (strcmp(names[i], name) == 0) {
            memmove(names[i], names[i + 1], (size_t)(nameCount - i - 1) * sizeof names[0]);
            nameCount--;
            if (nextName > i) nextName--;
            if (nextName >= nameCount) nextName = 0;
            return;
        }
}

// ---------- Un GIF descomprimido ----------

typedef struct {
    unsigned char *pixels;            // todos los fotogramas (de host->loadImage)
    int            width, height, frameCount;
    int            delays[MAX_FRAMES];
} Gif;

static void FreeGif(Gif *g)
{
    if (g->pixels != NULL) host->freeImage(g->pixels);
    g->pixels     = NULL;
    g->frameCount = 0;
}

// 1 = bien, 0 = no se pudo, -1 = demasiado grande. (Se puede llamar desde el hilo de fondo:
// no toca nada compartido)
static int LoadGif(const char *name, Gif *g)
{
    char path[PATH_MAX_LEN + 128];
    snprintf(path, sizeof path, "%s%s", folder, name);
    FILE *f = OpenUtf8File(path, "rb");
    if (f == NULL) return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *data = (n > 0 && n < (64L << 20)) ? malloc((size_t)n) : NULL;
    if (data != NULL && fread(data, 1, (size_t)n, f) != (size_t)n) { free(data); data = NULL; }
    fclose(f);
    if (data == NULL) return 0;
    int w = 0, h = 0;
    int frames = GifReadInfo(data, (int)n, &w, &h, g->delays, MAX_FRAMES);
    free(data);
    if (frames <= 0 || w <= 0 || h <= 0) return 0;
    if (frames > MAX_FRAMES || (double)w * h * 4.0 * frames > MAX_MEMORY) return -1;
    int lw, lh, lf;
    g->pixels = host->loadImage(path, &lw, &lh, &lf);
    if (g->pixels == NULL) return 0;
    g->width      = lw;
    g->height     = lh;
    g->frameCount = (lf < frames) ? lf : frames;
    if (g->frameCount <= 0) { FreeGif(g); return 0; }
    return 1;
}

// ---------- Preparar en segundo plano ----------

static Gif prepared;                 // listo para mostrarse (pixels != NULL)

static struct {
    bool  busy;                      // hay uno preparándose
    char  name[128];
    Gif   gif;
    int   result;
#if defined(_WIN32)
    HANDLE        thread;
    volatile LONG done;
#endif
} job;

static void Finish(void)             // (en el hilo principal) recoge el resultado
{
    job.busy = false;
    if (job.result == 1) { prepared = job.gif; job.gif.pixels = NULL; return; }
    FreeGif(&job.gif);
    if (job.result == -1) {
        char text[200];
        snprintf(text, sizeof text, "GIF demasiado grande, no se muestra: %.100s", job.name);
        host->notice(text, 1);
    }
    RemoveName(job.name);
}

#if defined(_WIN32)
static DWORD WINAPI JobThread(LPVOID unused)
{
    (void)unused;
    job.result = LoadGif(job.name, &job.gif);
    InterlockedExchange(&job.done, 1);
    return 0;
}
#endif

// ¿Terminó el de fondo? Si sí, recoge el resultado
static void Poll(void)
{
#if defined(_WIN32)
    if (!job.busy || InterlockedCompareExchange(&job.done, 0, 0) == 0) return;
    WaitForSingleObject(job.thread, INFINITE);   // (ya terminó: no espera)
    CloseHandle(job.thread);
    job.thread = NULL;
    Finish();
#endif
}

static void EnsureTicking(void);

void GifAnimPrepare(void)
{
    Poll();
    if (prepared.pixels != NULL || job.busy || nameCount == 0) return;
    snprintf(job.name, sizeof job.name, "%s", names[nextName]);
    nextName = (nextName + 1) % nameCount;
    memset(&job.gif, 0, sizeof job.gif);
    job.busy = true;
#if defined(_WIN32)
    job.done   = 0;
    job.thread = CreateThread(NULL, 0, JobThread, NULL, 0, NULL);
    if (job.thread == NULL) {        // sin hilo: se hace aquí mismo
        job.result = LoadGif(job.name, &job.gif);
        Finish();
    } else {
        EnsureTicking();
    }
#else
    job.result = LoadGif(job.name, &job.gif);
    Finish();
#endif
}

void GifAnimDropPrepared(void) { FreeGif(&prepared); }

// ---------- El que se ve ----------

static struct {
    bool         showing;
    Gif          gif;
    int          frame;
    double       frameUntil;
    double       hideAt;              // cuándo empieza a irse (0: hasta GifAnimHide)
    float        alpha;               // 0..1
    bool         fadingOut;
    unsigned int loads;               // (para que el "serial" cambie también al cambiar de GIF)
} cur;

static bool   pendingShow = false;   // pedido, pero el GIF aún se está preparando
static double pendingHold = 0.0;

static void Stop(void)
{
    FreeGif(&cur.gif);
    unsigned int loads = cur.loads;
    memset(&cur, 0, sizeof cur);
    cur.loads = loads;
}

static void Start(double now, double hold)
{
    Stop();
    cur.showing    = true;
    cur.gif        = prepared;
    prepared.pixels = NULL;
    cur.frame      = 0;
    cur.frameUntil = now + cur.gif.delays[0] / 1000.0;
    cur.hideAt     = hold > 0.0 ? now + hold : 0.0;
    cur.loads++;
    pendingShow    = false;
}

// Avanza fundidos y fotogramas. Devuelve false si ya terminó
static bool Advance(double now, float dt)
{
    if (!cur.showing) return false;
    if (dt > 0.1f) dt = 0.1f;   // (tras una pausa larga, el fundido no se salta)
    if (!cur.fadingOut && cur.hideAt > 0.0 && now >= cur.hideAt) cur.fadingOut = true;
    cur.alpha += cur.fadingOut ? -dt / (float)FADE_OUT : dt / (float)FADE_IN;
    if (cur.alpha > 1.0f) cur.alpha = 1.0f;
    if (cur.alpha <= 0.0f && cur.fadingOut) { Stop(); return false; }
    int guard = 0;
    while (now >= cur.frameUntil && guard++ < cur.gif.frameCount) {
        cur.frame = (cur.frame + 1) % cur.gif.frameCount;
        cur.frameUntil += cur.gif.delays[cur.frame] / 1000.0;
        if (now - cur.frameUntil > 1.0) cur.frameUntil = now;
    }
    return true;
}

static float Smooth(float a) { a = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a); return a * a * (3.0f - 2.0f * a); }

// Tamaño en pantalla: dentro de un recuadro del sizePercent % del lienzo, sin deformar, y
// siempre dentro del lienzo (dejando sitio a la sombra)
static void DisplaySize(int *w, int *h)
{
    float boxW = canvasW * sizePercent / 100.0f, boxH = canvasH * sizePercent / 100.0f;
    if (boxW > canvasW - 2 * SHADOW) boxW = (float)(canvasW - 2 * SHADOW);
    if (boxH > canvasH - 2 * SHADOW) boxH = (float)(canvasH - 2 * SHADOW);
    float s = boxW / cur.gif.width;
    if (cur.gif.height * s > boxH) s = boxH / cur.gif.height;
    *w = (int)(cur.gif.width * s + 0.5f);
    *h = (int)(cur.gif.height * s + 0.5f);
    if (*w < 1) *w = 1;
    if (*h < 1) *h = 1;
}

// ---------- Windows: la ventanita ----------

#if defined(_WIN32)

#define TICK_MS 15

static HWND           window    = NULL;   // la de Entia
static HWND           popup     = NULL;   // la de los GIF
static HMODULE        module    = NULL;
static const wchar_t *popupClass = NULL;
static bool           classDone = false;
static bool           ticking   = false;
static double         lastTick  = 0.0;

static double Now(void) { return (double)GetTickCount64() / 1000.0; }

static double SystemIdleSeconds(void)
{
    LASTINPUTINFO info;
    info.cbSize = sizeof info;
    if (!GetLastInputInfo(&info)) return 1e9;
    return (double)(GetTickCount() - info.dwTime) / 1000.0;
}

static HDC            memDC      = NULL;
static HBITMAP        bitmap     = NULL;
static HGDIOBJ        oldBitmap  = NULL;
static unsigned char *dib        = NULL;   // BGRA premultiplicado, de arriba abajo
static int            dibW = 0, dibH = 0;  // con la sombra incluida
static int            drawnFrame = -1;
static unsigned int   drawnLoads = 0;

static void FreeDib(void)
{
    if (memDC != NULL) { SelectObject(memDC, oldBitmap); DeleteDC(memDC); }
    if (bitmap != NULL) DeleteObject(bitmap);
    memDC = NULL; bitmap = NULL; dib = NULL; dibW = dibH = 0; drawnFrame = -1;
}

// Imagen de ese tamaño con la sombra ya pintada (el GIF va encima)
static bool PrepareDib(int imgW, int imgH)
{
    int w = imgW + 2 * SHADOW, h = imgH + 2 * SHADOW;
    if (dib != NULL && w == dibW && h == dibH) return true;
    FreeDib();
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize        = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    memDC  = CreateCompatibleDC(NULL);
    bitmap = (memDC != NULL) ? CreateDIBSection(memDC, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
    if (memDC == NULL || bitmap == NULL || bits == NULL) { FreeDib(); return false; }
    oldBitmap = SelectObject(memDC, bitmap);
    dib  = bits;
    dibW = w;
    dibH = h;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            float dx = 0.0f, dy = 0.0f;
            int   sy = y - 3;   // (la sombra, algo más abajo)
            if (x < SHADOW) dx = (float)(SHADOW - x); else if (x >= SHADOW + imgW) dx = (float)(x - (SHADOW + imgW - 1));
            if (sy < SHADOW) dy = (float)(SHADOW - sy); else if (sy >= SHADOW + imgH) dy = (float)(sy - (SHADOW + imgH - 1));
            float d = sqrtf(dx * dx + dy * dy) / SHADOW;
            float a = d >= 1.0f ? 0.0f : 0.30f * (1.0f - d) * (1.0f - d);
            unsigned char *p = dib + ((size_t)y * w + x) * 4;
            p[0] = p[1] = p[2] = 0;
            p[3] = (unsigned char)(a * 255.0f + 0.5f);
        }
    drawnFrame = -1;
    return true;
}

// El fotograma actual, escalado (bilineal), en BGRA premultiplicado
static void DrawFrame(int imgW, int imgH)
{
    const unsigned char *src = cur.gif.pixels + (size_t)cur.gif.width * cur.gif.height * 4 * (size_t)cur.frame;
    int   sw = cur.gif.width, sh = cur.gif.height;
    float fx = (float)sw / imgW, fy = (float)sh / imgH;
    for (int y = 0; y < imgH; y++) {
        float sy = (y + 0.5f) * fy - 0.5f;
        if (sy < 0.0f) sy = 0.0f;
        int   y0 = (int)sy;
        int   y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
        float ty = sy - y0;
        unsigned char *row = dib + ((size_t)(y + SHADOW) * dibW + SHADOW) * 4;
        for (int x = 0; x < imgW; x++) {
            float sx = (x + 0.5f) * fx - 0.5f;
            if (sx < 0.0f) sx = 0.0f;
            int   x0 = (int)sx;
            int   x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
            float tx = sx - x0;
            const unsigned char *a = src + ((size_t)y0 * sw + x0) * 4, *b = src + ((size_t)y0 * sw + x1) * 4;
            const unsigned char *c = src + ((size_t)y1 * sw + x0) * 4, *d = src + ((size_t)y1 * sw + x1) * 4;
            float px[4];
            for (int k = 0; k < 4; k++)
                px[k] = (a[k] * (1 - tx) + b[k] * tx) * (1 - ty) + (c[k] * (1 - tx) + d[k] * tx) * ty;
            float al = px[3] / 255.0f;
            unsigned char *o = row + (size_t)x * 4;
            o[0] = (unsigned char)(px[2] * al + 0.5f);
            o[1] = (unsigned char)(px[1] * al + 0.5f);
            o[2] = (unsigned char)(px[0] * al + 0.5f);
            o[3] = (unsigned char)(px[3] + 0.5f);
        }
    }
}

static void UpdatePopup(void)
{
    if (popup == NULL || window == NULL) return;
    if (!cur.showing || IsIconic(window)) {
        if (IsWindowVisible(popup)) ShowWindow(popup, SW_HIDE);
        if (!cur.showing) FreeDib();
        return;
    }
    int w, h;
    DisplaySize(&w, &h);
    if (!PrepareDib(w, h)) return;
    if (drawnFrame != cur.frame || drawnLoads != cur.loads) {
        DrawFrame(w, h);
        drawnFrame = cur.frame;
        drawnLoads = cur.loads;
    }
    POINT origin = { canvasX + (canvasW - w) / 2 - SHADOW, canvasY + (canvasH - h) / 2 - SHADOW };
    ClientToScreen(window, &origin);
    POINT         zero  = { 0, 0 };
    SIZE          size  = { dibW, dibH };
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, (BYTE)(Smooth(cur.alpha) * 255.0f + 0.5f), AC_SRC_ALPHA };
    UpdateLayeredWindow(popup, NULL, &origin, &size, memDC, &zero, 0, &blend, ULW_ALPHA);
    if (!IsWindowVisible(popup)) ShowWindow(popup, SW_SHOWNOACTIVATE);
}

// El temporizador (también funciona mientras se arrastra la ventana de Entia)
static void Tick(void)
{
    double now = Now();
    float  dt  = (float)(now - lastTick);
    lastTick   = now;
    Poll();
    if (pendingShow && prepared.pixels != NULL) Start(now, pendingHold);
    if (pendingShow && prepared.pixels == NULL && !job.busy) {
        if (nameCount > 0) GifAnimPrepare(); else pendingShow = false;
    }
    if (cur.showing && hideOnActivity && !cur.fadingOut && SystemIdleSeconds() < 0.5) cur.fadingOut = true;
    Advance(now, dt);
    UpdatePopup();
    if (!cur.showing && !pendingShow && !job.busy && popup != NULL) {   // nada que hacer: a dormir
        KillTimer(popup, 1);
        ticking = false;
    }
}

static void EnsureTicking(void)
{
    if (ticking || popup == NULL) return;
    lastTick = Now();
    SetTimer(popup, 1, TICK_MS, NULL);
    ticking = true;
}

static LRESULT CALLBACK PopupProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
        case WM_TIMER:         Tick(); return 0;
        case WM_NCHITTEST:     return HTTRANSPARENT;   // los clics pasan a Entia
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        default:               return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

static void CreatePopup(void)
{
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(void *)&CreatePopup, &module);
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize        = sizeof wc;
    wc.lpfnWndProc   = PopupProc;
    wc.hInstance     = module;
    wc.lpszClassName = popupClass;
    classDone = RegisterClassExW(&wc) != 0;
    // Ventana "propiedad" de Entia: siempre encima de ella, se minimiza con ella, sin botón en
    // la barra de tareas, y no recibe el foco ni los clics
    popup = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                            popupClass, L"", WS_POPUP, 0, 0, 1, 1, window, NULL, module, NULL);
}

void GifAnimReposition(void) { if (cur.showing) UpdatePopup(); }

#else   // ---------- Otros sistemas: los dibuja Entia ----------

static double frameTime = 0.0;   // el tiempo de Entia (de su último fotograma)
static double Now(void)         { return frameTime; }
static void EnsureTicking(void) { }
void GifAnimReposition(void)    { }

#endif

// ---------- Lo público ----------

void GifAnimInit(const EntiaHost *h, const char *gifFolder, const wchar_t *className)
{
    host = h;
    snprintf(folder, sizeof folder, "%s", gifFolder);
    memset(&cur, 0, sizeof cur);
    memset(&prepared, 0, sizeof prepared);
    memset(&job, 0, sizeof job);
    pendingShow = false;
    ListGifs();
#if defined(_WIN32)
    window     = (HWND)h->window;
    popupClass = className;
    if (window != NULL) CreatePopup();
#else
    (void)className;
#endif
}

void GifAnimShutdown(void)
{
#if defined(_WIN32)
    if (job.busy && job.thread != NULL) {   // que termine el de fondo antes de soltar nada
        WaitForSingleObject(job.thread, INFINITE);
        CloseHandle(job.thread);
        job.thread = NULL;
    }
    job.busy = false;
    if (popup != NULL) { KillTimer(popup, 1); DestroyWindow(popup); }
    popup   = NULL;
    ticking = false;
    FreeDib();
    if (classDone) UnregisterClassW(popupClass, module);
    classDone = false;
#endif
    FreeGif(&job.gif);
    FreeGif(&prepared);
    Stop();
    pendingShow = false;
}

bool GifAnimHasGifs(void)               { return nameCount > 0; }
void GifAnimSetSizePercent(int percent) { sizePercent = percent; GifAnimReposition(); }
void GifAnimHideOnActivity(bool on)     { hideOnActivity = on; }
bool GifAnimShowing(void)               { return cur.showing || pendingShow; }

void GifAnimShow(double hold)
{
    if (nameCount == 0 && prepared.pixels == NULL) return;
    Poll();
    if (prepared.pixels != NULL) {
        Start(Now(), hold);
    } else {
        pendingShow = true;
        pendingHold = hold;
        GifAnimPrepare();
    }
    EnsureTicking();
#if defined(_WIN32)
    UpdatePopup();
#endif
}

void GifAnimKeep(double hold)
{
    if (pendingShow) { pendingHold = hold; return; }
    if (!cur.showing || hold <= 0.0) return;
    cur.hideAt    = Now() + hold;
    cur.fadingOut = false;
}

void GifAnimHide(void)
{
    pendingShow = false;
    if (cur.showing) cur.fadingOut = true;
}

void GifAnimFrame(const EntiaFrame *f, EntiaOverlay *overlay)
{
    canvasX = f->canvasX;
    canvasY = f->canvasY;
    canvasW = f->canvasWidth;
    canvasH = f->canvasHeight;
#if defined(_WIN32)
    (void)overlay;
    Poll();
    if (job.busy || pendingShow || cur.showing) EnsureTicking();
#else
    // Fuera de Windows todo va con los fotogramas de Entia
    frameTime = f->time;
    if (pendingShow && prepared.pixels != NULL) Start(f->time, pendingHold);
    if (cur.showing && hideOnActivity && !cur.fadingOut && f->userActive) cur.fadingOut = true;
    if (!Advance(f->time, f->dt)) return;
    int w, h;
    DisplaySize(&w, &h);
    overlay->pixels     = cur.gif.pixels + (size_t)cur.gif.width * cur.gif.height * 4 * (size_t)cur.frame;
    overlay->width      = cur.gif.width;
    overlay->height     = cur.gif.height;
    overlay->serial     = cur.loads * 100000u + (unsigned int)cur.frame;
    overlay->alpha      = Smooth(cur.alpha);
    overlay->drawWidth  = w;
    overlay->drawHeight = h;
#endif
}
