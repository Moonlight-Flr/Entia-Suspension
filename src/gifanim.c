// Suspensión — extensión para Entia
// © 2026 Moonlight
// SPDX-License-Identifier: MIT

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "gifanim.h"
#include "gifdecode.h"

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
#define PATH_MAX_LEN  1024
#define RETRY_AFTER   1.0                      // tras uno que no vale, el siguiente al segundo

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
static int (*chooser)(void) = NULL; // quién elige el siguiente (NULL: por turnos)

static int CompareNames(const void *a, const void *b) { return strcmp(a, b); }

// Los que no valen (no cumplen los límites o están dañados) no se vuelven a intentar, salvo que
// cambie el archivo (se mira su tamaño). Y de los que se reducen, se avisa una sola vez
#define MEMO_MAX 64
typedef struct { char name[128]; long long size; char why[200]; } Memo;
static Memo rejected[MEMO_MAX], rescaledSeen[MEMO_MAX];
static int  rejectedCount = 0, rescaledCount = 0;

static long long FileSize(const char *name)
{
    char path[PATH_MAX_LEN + 128];
    snprintf(path, sizeof path, "%s%s", folder, name);
    FILE *f = OpenUtf8File(path, "rb");
    if (f == NULL) return -1;
    fseek(f, 0, SEEK_END);
    long long size = ftell(f);
    fclose(f);
    return size;
}

static bool InMemo(const Memo *list, int n, const char *name, long long size)
{
    for (int i = 0; i < n; i++)
        if (list[i].size == size && strcmp(list[i].name, name) == 0) return true;
    return false;
}

static void AddMemo(Memo *list, int *n, const char *name, long long size, const char *why)
{
    if (*n >= MEMO_MAX || InMemo(list, *n, name, size)) return;
    snprintf(list[*n].name, sizeof list[*n].name, "%.127s", name);
    snprintf(list[*n].why, sizeof list[*n].why, "%s", why != NULL ? why : "");
    list[*n].size = size;
    (*n)++;
}

const char *GifAnimRejectedWhy(const char *name)
{
    for (int i = 0; i < rejectedCount; i++)
        if (strcmp(rejected[i].name, name) == 0) return rejected[i].why;
    return NULL;
}

static void ListGifs(void)
{
    nameCount = nextName = 0;
#if defined(_WIN32)
    char    pattern[PATH_MAX_LEN];
    wchar_t wpattern[PATH_MAX_LEN];
    int len = snprintf(pattern, sizeof pattern, "%s*.gif", folder);
    if (len < 0 || len >= (int)sizeof pattern) return;   // ruta demasiado larga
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
    // Fuera los que ya se sabe que no valen
    int kept = 0;
    for (int i = 0; i < nameCount; i++)
        if (rejectedCount == 0 || !InMemo(rejected, rejectedCount, names[i], FileSize(names[i])))
            memmove(names[kept++], names[i], sizeof names[0]);
    nameCount = kept;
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

typedef GifData Gif;   // (gifdecode.h: todos los fotogramas, ya reducidos si hacía falta)

static void FreeGif(Gif *g) { GifDataFree(g); }

// 0 = bien, o los GIF_PROBLEM_... (gifdecode.h). (Se puede llamar desde el hilo de fondo: no
// toca nada compartido)
static int LoadGif(const char *name, Gif *g)
{
    char path[PATH_MAX_LEN + 128];
    snprintf(path, sizeof path, "%s%s", folder, name);
    return GifDecodeFile(path, g);
}

// ---------- Avisos ----------

// El aviso (y, en 'why', solo el motivo, para recordarlo)
static void ReportProblems(const char *name, const Gif *g, int problems, char *why, int whySize)
{
    char text[300];
    int  limits = problems & (GIF_PROBLEM_FILE | GIF_PROBLEM_SIZE | GIF_PROBLEM_FRAMES);
    if (limits == (GIF_PROBLEM_FILE | GIF_PROBLEM_SIZE | GIF_PROBLEM_FRAMES)) {
        snprintf(why, (size_t)whySize, "no cumple ninguna especificación (peso, tamaño y fotogramas)");
    } else if (limits != 0) {
        char parts[3][80];
        int  n = 0;
        if (limits & GIF_PROBLEM_FILE)   snprintf(parts[n++], 80, "pesa %.0f MB (máx. %d)", g->fileMB, GIF_MAX_FILE_MB);
        if (limits & GIF_PROBLEM_SIZE)   snprintf(parts[n++], 80, "mide %d×%d (máx. %d×%d)", g->sourceWidth, g->sourceHeight, GIF_MAX_SIDE, GIF_MAX_SIDE);
        if (limits & GIF_PROBLEM_FRAMES) {
            if (g->maxFrames >= GIF_MAX_FRAMES) snprintf(parts[n++], 80, "tiene %d fotogramas (máx. %d)", g->sourceFrames, g->maxFrames);
            else snprintf(parts[n++], 80, "tiene %d fotogramas (máx. %d con ese tamaño)", g->sourceFrames, g->maxFrames);
        }
        snprintf(why, (size_t)whySize, "%s%s%s", parts[0], n > 1 ? " y " : "", n > 1 ? parts[1] : "");
    } else {
        snprintf(why, (size_t)whySize, "no es un GIF o está dañado");
    }
    snprintf(text, sizeof text, "«%.80s» no se usa: %s", name, why);
    host->notice(text, 1);
}

// ---------- Preparar en segundo plano ----------

static Gif prepared;                 // listo para mostrarse (pixels != NULL)

static double retryAt = 0.0;          // tras uno que no vale, no se intenta otro hasta entonces
static double Now(void);

static struct {
    bool  busy;                      // hay uno preparándose
    char  name[128];
    Gif   gif;
    int   result;                    // 0 = bien, o los GIF_PROBLEM_...
#if defined(_WIN32)
    HANDLE        thread;
    volatile LONG done;
#endif
} job;

static void Finish(void)             // (en el hilo principal) recoge el resultado
{
    job.busy = false;
    if (job.result == 0) {
        long long size = job.gif.rescaled ? FileSize(job.name) : 0;
        if (job.gif.rescaled && !InMemo(rescaledSeen, rescaledCount, job.name, size)) {
            char text[300];
            snprintf(text, sizeof text, "«%.80s» es de %d×%d: se muestra reducido a %d×%d",
                     job.name, job.gif.sourceWidth, job.gif.sourceHeight, job.gif.width, job.gif.height);
            host->notice(text, 1);
            AddMemo(rescaledSeen, &rescaledCount, job.name, size, NULL);
        }
        prepared = job.gif;
        job.gif.pixels = NULL;
        return;
    }
    char why[200];
    ReportProblems(job.name, &job.gif, job.result, why, sizeof why);
    FreeGif(&job.gif);
    AddMemo(rejected, &rejectedCount, job.name, FileSize(job.name), why);
    RemoveName(job.name);
    retryAt = Now() + RETRY_AFTER;   // el siguiente, al segundo (para que se lea el aviso)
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
    if (prepared.pixels != NULL || job.busy || nameCount == 0 || Now() < retryAt) return;
    int pick = nextName;
    if (chooser != NULL) {
        pick = chooser();
        if (pick < 0 || pick >= nameCount) pick = 0;
    } else {
        nextName = (nextName + 1) % nameCount;
    }
    snprintf(job.name, sizeof job.name, "%.127s", names[pick]);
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

// ---------- Repuesto: «No hay GIF útiles» ----------
// Si en la carpeta no hay ningún GIF que se pueda usar, sale esto en su lugar: un recuadro con
// el aviso y una barra de carga que se mueve (dibujado aquí mismo, sin archivos)

#define FB_W       384
#define FB_H       216
#define FB_FRAMES  24
#define FB_DELAY   60

// Letras de 5×7 (cada fila, 5 bits de izquierda a derecha): solo las que hacen falta
static const struct { char c; unsigned char rows[7]; } FONT[] = {
    { 'A', { 14, 17, 17, 31, 17, 17, 17 } }, { 'C', { 14, 17, 16, 16, 16, 17, 14 } },
    { 'E', { 31, 16, 16, 30, 16, 16, 31 } }, { 'F', { 31, 16, 16, 30, 16, 16, 16 } },
    { 'G', { 14, 17, 16, 23, 17, 17, 15 } }, { 'H', { 17, 17, 17, 31, 17, 17, 17 } },
    { 'I', { 14,  4,  4,  4,  4,  4, 14 } }, { 'L', { 16, 16, 16, 16, 16, 16, 31 } },
    { 'N', { 17, 25, 21, 19, 17, 17, 17 } }, { 'O', { 14, 17, 17, 17, 17, 17, 14 } },
    { 'P', { 30, 17, 17, 30, 16, 16, 16 } }, { 'R', { 30, 17, 17, 30, 20, 18, 17 } },
    { 'S', { 15, 16, 16, 14,  1,  1, 30 } }, { 'T', { 31,  4,  4,  4,  4,  4,  4 } },
    { 'U', { 17, 17, 17, 17, 17, 17, 14 } }, { 'V', { 17, 17, 17, 17, 17, 10,  4 } },
    { 'Y', { 17, 17, 10,  4,  4,  4,  4 } },
};

static void FbPixel(unsigned char *img, int x, int y, const unsigned char rgba[4])
{
    if (x < 0 || y < 0 || x >= FB_W || y >= FB_H) return;
    memcpy(img + ((size_t)y * FB_W + x) * 4, rgba, 4);
}

static void FbRect(unsigned char *img, int x, int y, int w, int h, const unsigned char rgba[4])
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) FbPixel(img, i, j, rgba);
}

// Texto en mayúsculas (UTF-8: también "Ú"), centrado en 'y', con letras de 'scale' píxeles
static void FbText(unsigned char *img, const char *text, int y, int scale, const unsigned char rgba[4])
{
    int chars = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) if ((*p & 0xC0) != 0x80) chars++;
    int x = (FB_W - chars * 6 * scale + scale) / 2;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        if ((*p & 0xC0) == 0x80) continue;
        bool accent = (p[0] == 0xC3 && p[1] == 0x9A);   // Ú
        char c = accent ? 'U' : (char)*p;
        for (size_t k = 0; k < sizeof FONT / sizeof FONT[0]; k++) {
            if (FONT[k].c != c) continue;
            for (int row = 0; row < 7; row++)
                for (int col = 0; col < 5; col++)
                    if (FONT[k].rows[row] & (16 >> col)) FbRect(img, x + col * scale, y + row * scale, scale, scale, rgba);
            if (accent) {   // la tilde, encima
                FbRect(img, x + 3 * scale, y - 3 * scale, scale, scale, rgba);
                FbRect(img, x + 2 * scale, y - 2 * scale, scale, scale, rgba);
            }
        }
        x += 6 * scale;
    }
}

static bool MakeFallback(Gif *g)
{
    memset(g, 0, sizeof *g);
    size_t frameBytes = (size_t)FB_W * FB_H * 4;
    g->pixels = malloc(frameBytes * FB_FRAMES);
    if (g->pixels == NULL) return false;
    static const unsigned char back[4]   = {  40,  42,  48, 240 }, border[4] = {  92,  96, 108, 255 };
    static const unsigned char text[4]   = { 236, 236, 242, 255 }, muted[4]  = { 160, 164, 176, 255 };
    static const unsigned char accent[4] = {  96, 156, 240, 255 }, track[4]  = {  60,  63,  72, 255 };
    const int barX = 62, barY = 150, barW = FB_W - 124, barH = 16, block = 72;
    for (int f = 0; f < FB_FRAMES; f++) {
        unsigned char *img = g->pixels + frameBytes * (size_t)f;
        memset(img, 0, frameBytes);
        FbRect(img, 2, 2, FB_W - 4, FB_H - 4, back);   // recuadro con borde (esquinas recortadas)
        FbRect(img, 4, 0, FB_W - 8, 2, border);  FbRect(img, 4, FB_H - 2, FB_W - 8, 2, border);
        FbRect(img, 0, 4, 2, FB_H - 8, border);  FbRect(img, FB_W - 2, 4, 2, FB_H - 8, border);
        FbRect(img, 2, 2, 2, 2, border); FbRect(img, FB_W - 4, 2, 2, 2, border);
        FbRect(img, 2, FB_H - 4, 2, 2, border); FbRect(img, FB_W - 4, FB_H - 4, 2, 2, border);
        FbText(img, "NO HAY GIF \xC3\x9ATILES", 48, 3, text);
        FbText(img, "REVISA LA CARPETA GIFS", 100, 2, muted);
        FbRect(img, barX, barY, barW, barH, track);    // barra de carga: un bloque que avanza
        int start = (barW + block) * f / FB_FRAMES - block;
        for (int x = start; x < start + block; x++)
            if (x >= 0 && x < barW) FbRect(img, barX + x, barY, 1, barH, accent);
        g->delays[f] = FB_DELAY;
    }
    g->width = FB_W;
    g->height = FB_H;
    g->frameCount = FB_FRAMES;
    return true;
}

// ---------- El que se ve ----------

static struct {
    bool         showing;
    Gif          gif;
    int          frame;
    double       frameUntil;
    double       hideAt;              // cuándo empieza a irse (0: hasta GifAnimHide)
    float        alpha;               // 0..1
    bool         fadingOut;
    bool         preview;             // vista previa del tamaño: no se va por usar el ratón
    unsigned int loads;               // (para que el "serial" cambie también al cambiar de GIF)
} cur;

static bool   pendingShow = false;   // pedido, pero el GIF aún se está preparando
static double pendingHold = 0.0;
static bool   pendingPreview = false;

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
    cur.preview    = pendingPreview;
    cur.loads++;
    pendingShow    = false;
    pendingPreview = false;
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
        if (nameCount > 0) GifAnimPrepare();                    // (si el anterior no valía, al segundo)
        else if (!MakeFallback(&prepared)) pendingShow = false; // ya no queda ninguno: el repuesto
    }
    if (cur.showing && hideOnActivity && !cur.preview && !cur.fadingOut && SystemIdleSeconds() < 0.5) cur.fadingOut = true;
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
int  GifAnimCount(void)                 { return nameCount; }
const char *GifAnimName(int index)      { return (index >= 0 && index < nameCount) ? names[index] : ""; }
void GifAnimSetChooser(int (*choose)(void)) { chooser = choose; }
void GifAnimRescan(void)                { ListGifs(); }

int GifAnimFind(const char *name)
{
    for (int i = 0; i < nameCount; i++)
        if (strcmp(names[i], name) == 0) return i;
    return -1;
}
void GifAnimSetSizePercent(int percent) { sizePercent = percent; GifAnimReposition(); }
void GifAnimHideOnActivity(bool on)     { hideOnActivity = on; }
bool GifAnimShowing(void)               { return cur.showing || pendingShow; }

static void ShowNext(double hold, bool preview)
{
    Poll();
    pendingPreview = preview;
    if (nameCount == 0 && prepared.pixels == NULL && !job.busy) MakeFallback(&prepared);   // ninguno vale
    if (prepared.pixels == NULL && nameCount == 0 && !job.busy) return;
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

void GifAnimShow(double hold) { ShowNext(hold, false); }

void GifAnimPreview(double hold)
{
    if (cur.showing) {                     // ya se ve (o se está yendo): sigue, otra vez nítido
        GifAnimKeep(hold);
        cur.preview = true;
    } else if (pendingShow) {
        pendingHold    = hold;
        pendingPreview = true;
    } else {
        ShowNext(hold, true);
    }
}

bool GifAnimPreviewing(void) { return cur.showing ? cur.preview : (pendingShow && pendingPreview); }

void GifAnimKeep(double hold)
{
    if (pendingShow) { pendingHold = hold; return; }
    if (!cur.showing || hold <= 0.0) return;
    cur.hideAt    = Now() + hold;
    cur.fadingOut = false;
}

void GifAnimHide(void)
{
    pendingShow    = false;
    pendingPreview = false;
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
    if (pendingShow && prepared.pixels == NULL && !job.busy) {
        if (nameCount > 0) GifAnimPrepare();
        else if (!MakeFallback(&prepared)) pendingShow = false;
    }
    if (pendingShow && prepared.pixels != NULL) Start(f->time, pendingHold);
    if (cur.showing && hideOnActivity && !cur.preview && !cur.fadingOut && f->userActive) cur.fadingOut = true;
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
