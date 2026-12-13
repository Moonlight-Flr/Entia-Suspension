// Suspensión — extensión para Entia
// © 2026 Moonlight
// SPDX-License-Identifier: MIT

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gifdecode.h"

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#endif

#define MIN_DELAY_MS   20    // los navegadores tratan 0 y 10 ms como 100 ms; aquí igual
#define SLOW_DELAY_MS 100
#define MAX_CODES     4096   // LZW de GIF: códigos de hasta 12 bits
#define MAX_FRAME_SIDE 4096  // un fotograma más grande que esto se da por dañado
#define NOT_WRITTEN   0xFFFF // píxel que el fotograma no llegó a traer (GIF cortado)

// ---------- Leer el archivo poco a poco ----------

typedef struct {
    FILE         *f;
    unsigned char buf[1 << 16];
    size_t        len, pos;
    int           eof;
} Reader;

static int ReadByte(Reader *r)
{
    if (r->pos >= r->len) {
        if (r->eof) return -1;
        r->len = fread(r->buf, 1, sizeof r->buf, r->f);
        r->pos = 0;
        if (r->len == 0) { r->eof = 1; return -1; }
    }
    return r->buf[r->pos++];
}

static int ReadWord(Reader *r)
{
    int a = ReadByte(r), b = ReadByte(r);
    return (a < 0 || b < 0) ? -1 : (a | (b << 8));
}

static int Skip(Reader *r, int n)
{
    while (n-- > 0) if (ReadByte(r) < 0) return 0;
    return 1;
}

static int SkipSubBlocks(Reader *r)   // bloques de datos: [n][n bytes]... terminados en 0
{
    for (;;) {
        int n = ReadByte(r);
        if (n < 0) return 0;
        if (n == 0) return 1;
        if (!Skip(r, n)) return 0;
    }
}

static FILE *OpenUtf8(const char *path)
{
#if defined(_WIN32)
    wchar_t wpath[1100];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, 1100)) return NULL;
    return _wfopen(wpath, L"rb");
#else
    return fopen(path, "rb");
#endif
}

// ---------- Cabecera y paletas ----------

typedef struct {
    int           width, height;
    unsigned char globalPalette[256 * 3];
    int           globalColors;    // 0 = no tiene
} Header;

static int ReadHeader(Reader *r, Header *h)
{
    unsigned char sig[6];
    for (int i = 0; i < 6; i++) { int c = ReadByte(r); if (c < 0) return 0; sig[i] = (unsigned char)c; }
    if (memcmp(sig, "GIF87a", 6) != 0 && memcmp(sig, "GIF89a", 6) != 0) return 0;
    h->width  = ReadWord(r);
    h->height = ReadWord(r);
    int packed = ReadByte(r);
    if (h->width <= 0 || h->height <= 0 || packed < 0 || !Skip(r, 2)) return 0;   // (fondo y proporción)
    h->globalColors = (packed & 0x80) ? (2 << (packed & 7)) : 0;
    for (int i = 0; i < h->globalColors * 3; i++) {
        int c = ReadByte(r);
        if (c < 0) return 0;
        h->globalPalette[i] = (unsigned char)c;
    }
    return 1;
}

// ---------- Primera pasada: contar fotogramas (sin descomprimir) ----------

static int Scan(Reader *r, Header *h, int *frames)
{
    *frames = 0;
    if (!ReadHeader(r, h)) return 0;
    for (;;) {
        int b = ReadByte(r);
        if (b == 0x3B || (b < 0 && *frames > 0)) return 1;   // final (o cortado tras algún fotograma)
        if (b == 0x21) {                                      // extensión
            if (ReadByte(r) < 0 || !SkipSubBlocks(r)) return *frames > 0;
        } else if (b == 0x2C) {                               // imagen
            if (!Skip(r, 8)) return *frames > 0;
            int packed = ReadByte(r);
            if (packed < 0) return *frames > 0;
            if ((packed & 0x80) && !Skip(r, (2 << (packed & 7)) * 3)) return *frames > 0;
            if (ReadByte(r) < 0 || !SkipSubBlocks(r)) return *frames > 0;
            (*frames)++;
        } else {
            return *frames > 0;   // algo raro: vale lo que haya hasta aquí
        }
    }
}

// ---------- LZW ----------

typedef struct {
    Reader      *r;
    int          blockLeft;
    unsigned int bits;
    int          bitCount;
    int          done;   // se acabaron los bloques de datos (ya se leyó el 0 final)
} BitInput;

static int NextDataByte(BitInput *in)
{
    if (in->done) return -1;
    if (in->blockLeft == 0) {
        int n = ReadByte(in->r);
        if (n <= 0) { in->done = 1; return -1; }
        in->blockLeft = n;
    }
    in->blockLeft--;
    return ReadByte(in->r);
}

static int ReadCode(BitInput *in, int size)
{
    while (in->bitCount < size) {
        int c = NextDataByte(in);
        if (c < 0) return -1;
        in->bits |= (unsigned int)c << in->bitCount;
        in->bitCount += 8;
    }
    int code = (int)(in->bits & ((1u << size) - 1));
    in->bits >>= size;
    in->bitCount -= size;
    return code;
}

typedef struct {
    unsigned short prefix[MAX_CODES];
    unsigned char  suffix[MAX_CODES];
    unsigned char  stack[MAX_CODES + 1];
} LzwTables;

// Descomprime los índices de un fotograma (fw × fh) en 'out', en el orden de las filas
// (deshaciendo el entrelazado). Lo que falte (GIF cortado) queda como NOT_WRITTEN
static void DecodeImage(Reader *r, LzwTables *t, int minCode, int fw, int fh, int interlaced,
                        unsigned short *out)
{
    for (int i = 0; i < fw * fh; i++) out[i] = NOT_WRITTEN;
    BitInput in = { r, 0, 0, 0, 0 };
    int clear = 1 << minCode, eoi = clear + 1;
    int size = minCode + 1, next = eoi + 1, prev = -1, first = 0;

    static const int START[4] = { 0, 4, 2, 1 }, STEP[4] = { 8, 8, 4, 2 };
    int row = 0, col = 0, pass = 0;
    int finished = (fw <= 0 || fh <= 0);

    while (!finished) {
        int code = ReadCode(&in, size);
        if (code < 0 || code == eoi) break;
        if (code == clear) { size = minCode + 1; next = eoi + 1; prev = -1; continue; }

        int top = 0, cur = code;
        if (prev < 0) {
            if (code >= clear) break;   // dañado
            t->stack[top++] = (unsigned char)code;
            first = code;
        } else {
            if (code > next) break;          // dañado
            if (code == next) {              // el caso "KwKwK"
                t->stack[top++] = (unsigned char)first;
                cur = prev;
            }
            while (cur >= clear && top < MAX_CODES) {
                t->stack[top++] = t->suffix[cur];
                cur = t->prefix[cur];
            }
            first = cur;
            t->stack[top++] = (unsigned char)cur;
            if (next < MAX_CODES) {
                t->prefix[next] = (unsigned short)prev;
                t->suffix[next] = (unsigned char)first;
                next++;
                if (next == (1 << size) && size < 12) size++;
            }
        }
        prev = code;

        while (top > 0 && !finished) {   // (la pila está al revés)
            out[row * fw + col] = t->stack[--top];
            if (++col == fw) {
                col = 0;
                if (interlaced) {
                    row += STEP[pass];
                    while (row >= fh && pass < 3) row = START[++pass];
                } else {
                    row++;
                }
                if (row >= fh) finished = 1;
            }
        }
    }
    // Lo que quede de los datos de este fotograma se salta
    if (!in.done) {
        Skip(r, in.blockLeft);
        SkipSubBlocks(r);
    }
}

// ---------- Reducir un fotograma (media de cada zona, teniendo en cuenta la transparencia) ----------

static void Shrink(const unsigned char *src, int sw, int sh, unsigned char *dst, int dw, int dh)
{
    for (int oy = 0; oy < dh; oy++) {
        int y0 = (int)((long long)oy * sh / dh), y1 = (int)((long long)(oy + 1) * sh / dh);
        if (y1 <= y0) y1 = y0 + 1;
        for (int ox = 0; ox < dw; ox++) {
            int x0 = (int)((long long)ox * sw / dw), x1 = (int)((long long)(ox + 1) * sw / dw);
            if (x1 <= x0) x1 = x0 + 1;
            unsigned long long r = 0, g = 0, b = 0, a = 0, n = 0;
            for (int y = y0; y < y1; y++) {
                const unsigned char *p = src + ((size_t)y * sw + x0) * 4;
                for (int x = x0; x < x1; x++, p += 4) {
                    r += (unsigned long long)p[0] * p[3];
                    g += (unsigned long long)p[1] * p[3];
                    b += (unsigned long long)p[2] * p[3];
                    a += p[3];
                    n++;
                }
            }
            unsigned char *q = dst + ((size_t)oy * dw + ox) * 4;
            if (a == 0) { q[0] = q[1] = q[2] = q[3] = 0; continue; }
            q[0] = (unsigned char)(r / a);
            q[1] = (unsigned char)(g / a);
            q[2] = (unsigned char)(b / a);
            q[3] = (unsigned char)((a + n / 2) / n);
        }
    }
}

// ---------- Segunda pasada: descomprimir y componer ----------

static int Decode(Reader *r, GifData *g, int outW, int outH)
{
    Header h;
    if (!ReadHeader(r, &h)) return 0;
    size_t canvasBytes = (size_t)h.width * h.height * 4, outBytes = (size_t)outW * outH * 4;
    unsigned char  *canvas = calloc(1, canvasBytes);
    unsigned char  *saved  = NULL;                    // para "volver a lo de antes" (método 3)
    unsigned short *index  = NULL;
    size_t          indexSize = 0;
    LzwTables      *tables = malloc(sizeof *tables);
    g->pixels = malloc(outBytes * (size_t)g->sourceFrames);
    if (canvas == NULL || tables == NULL || g->pixels == NULL) {
        free(canvas); free(tables); free(g->pixels); g->pixels = NULL;
        return 0;
    }

    int delay = 0, disposal = 0, transparent = -1;            // del bloque de control actual
    int prevDisposal = 0, px = 0, py = 0, pw = 0, ph = 0;     // del fotograma anterior
    int frames = 0;

    while (frames < g->sourceFrames) {
        int b = ReadByte(r);
        if (b == 0x3B || b < 0) break;
        if (b == 0x21) {
            int label = ReadByte(r);
            if (label == 0xF9) {   // control: método de borrado, duración y color transparente
                int n = ReadByte(r);
                if (n >= 4) {
                    int packed = ReadByte(r);
                    delay       = ReadWord(r) * 10;
                    int t       = ReadByte(r);
                    disposal    = (packed >> 2) & 7;
                    transparent = (packed & 1) ? t : -1;
                    Skip(r, n - 4);
                } else if (n > 0) {
                    Skip(r, n);
                }
                if (!SkipSubBlocks(r)) break;
            } else if (label < 0 || !SkipSubBlocks(r)) {
                break;
            }
            continue;
        }
        if (b != 0x2C) break;

        int fx = ReadWord(r), fy = ReadWord(r), fw = ReadWord(r), fh = ReadWord(r);
        int packed = ReadByte(r);
        if (fx < 0 || fy < 0 || fw < 0 || fh < 0 || packed < 0 || fw > MAX_FRAME_SIDE || fh > MAX_FRAME_SIDE) break;
        unsigned char localPalette[256 * 3];
        int localColors = (packed & 0x80) ? (2 << (packed & 7)) : 0;
        for (int i = 0; i < localColors * 3; i++) {
            int c = ReadByte(r);
            if (c < 0) { localColors = -1; break; }
            localPalette[i] = (unsigned char)c;
        }
        int minCode = ReadByte(r);
        if (localColors < 0 || minCode < 2 || minCode > 11) break;

        // Lo que dejó el fotograma anterior
        if (prevDisposal == 2) {   // borrar su zona (queda transparente, como en los navegadores)
            for (int y = py; y < py + ph && y < h.height; y++)
                for (int x = px; x < px + pw && x < h.width; x++)
                    memset(canvas + ((size_t)y * h.width + x) * 4, 0, 4);
        } else if (prevDisposal == 3 && saved != NULL) {
            memcpy(canvas, saved, canvasBytes);
        }
        if (disposal == 3) {
            if (saved == NULL) saved = malloc(canvasBytes);
            if (saved != NULL) memcpy(saved, canvas, canvasBytes);
        }

        // Índices del fotograma
        size_t need = (size_t)fw * fh;
        if (need > indexSize) {
            unsigned short *grown = realloc(index, need * sizeof *index);
            if (grown == NULL) break;
            index = grown;
            indexSize = need;
        }
        DecodeImage(r, tables, minCode, fw, fh, (packed & 0x40) != 0, index);

        // Dibujarlo encima de lo que había
        const unsigned char *pal    = localColors > 0 ? localPalette : h.globalPalette;
        int                  colors = localColors > 0 ? localColors : h.globalColors;
        for (int y = 0; y < fh; y++) {
            int cy = fy + y;
            if (cy >= h.height) break;
            for (int x = 0; x < fw; x++) {
                int cx = fx + x;
                if (cx >= h.width) break;
                int i = index[(size_t)y * fw + x];
                if (i == NOT_WRITTEN || i == transparent) continue;
                unsigned char *p = canvas + ((size_t)cy * h.width + cx) * 4;
                if (i < colors) { p[0] = pal[i * 3]; p[1] = pal[i * 3 + 1]; p[2] = pal[i * 3 + 2]; }
                else            { p[0] = p[1] = p[2] = (unsigned char)i; }   // sin paleta: gris
                p[3] = 255;
            }
        }

        // Guardarlo (reducido si hace falta)
        unsigned char *dst = g->pixels + outBytes * (size_t)frames;
        if (outW == h.width && outH == h.height) memcpy(dst, canvas, canvasBytes);
        else                                     Shrink(canvas, h.width, h.height, dst, outW, outH);
        g->delays[frames] = (delay < MIN_DELAY_MS) ? SLOW_DELAY_MS : delay;
        frames++;

        prevDisposal = disposal; px = fx; py = fy; pw = fw; ph = fh;
        delay = 0; disposal = 0; transparent = -1;
    }

    free(canvas); free(saved); free(index); free(tables);
    g->frameCount = frames;
    if (frames == 0) { free(g->pixels); g->pixels = NULL; return 0; }
    return 1;
}

// ---------- Lo público ----------

int GifDecodeFile(const char *path, GifData *g)
{
    memset(g, 0, sizeof *g);
    FILE *f = OpenUtf8(path);
    if (f == NULL) return GIF_PROBLEM_BROKEN;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    g->fileMB = (size > 0) ? (double)size / (1024.0 * 1024.0) : 0.0;

    Reader *r = calloc(1, sizeof *r);
    if (r == NULL) { fclose(f); return GIF_PROBLEM_BROKEN; }
    r->f = f;

    int problems = 0;
    if (size <= 0) problems |= GIF_PROBLEM_BROKEN;
    if (g->fileMB > GIF_MAX_FILE_MB) problems |= GIF_PROBLEM_FILE;

    Header h;
    int     frames = 0, outW = 0, outH = 0;
    if (!(problems & GIF_PROBLEM_BROKEN)) {   // (también uno que pesa demasiado: para decir todo lo que no cumple)
        if (!Scan(r, &h, &frames) || frames <= 0) {
            problems |= GIF_PROBLEM_BROKEN;
        } else {
            g->sourceWidth  = h.width;
            g->sourceHeight = h.height;
            g->sourceFrames = frames;
            outW = h.width;
            outH = h.height;
            if (outW > GIF_FIT_SIDE || outH > GIF_FIT_SIDE) {   // se reduce para caber en FIT × FIT
                double s = (outW > outH) ? (double)GIF_FIT_SIDE / outW : (double)GIF_FIT_SIDE / outH;
                outW = (int)(outW * s + 0.5);
                outH = (int)(outH * s + 0.5);
                if (outW < 1) outW = 1;
                if (outH < 1) outH = 1;
                g->rescaled = 1;
            }
            g->maxFrames = GifMaxFrames(outW, outH);
            if (h.width > GIF_MAX_SIDE || h.height > GIF_MAX_SIDE) problems |= GIF_PROBLEM_SIZE;
            if (frames > g->maxFrames)                             problems |= GIF_PROBLEM_FRAMES;
        }
    }

    if (problems == 0) {
        fseek(f, 0, SEEK_SET);
        r->len = r->pos = 0;
        r->eof = 0;
        if (Decode(r, g, outW, outH)) {
            g->width  = outW;
            g->height = outH;
        } else {
            problems |= GIF_PROBLEM_BROKEN;
        }
    }
    free(r);
    fclose(f);
    return problems;
}

int GifMaxFrames(int width, int height)
{
    double frameBytes = (double)width * height * 4.0;
    if (frameBytes <= 0.0) return GIF_MAX_FRAMES;
    double n = (double)GIF_MAX_MEMORY_MB * 1000.0 * 1000.0 / frameBytes;   // (MB de 1000 × 1000: 500 × 500 da 150 justos)
    return (n >= GIF_MAX_FRAMES) ? GIF_MAX_FRAMES : (n < 1.0 ? 1 : (int)n);
}

void GifDataFree(GifData *g)
{
    free(g->pixels);
    g->pixels     = NULL;
    g->frameCount = 0;
}
