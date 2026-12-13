// Suspensión — extensión para Entia
// © 2026 Moonlight
// SPDX-License-Identifier: MIT

#include <string.h>
#include "gifinfo.h"

#define MIN_DELAY_MS   20    // los navegadores tratan 0 y 10 ms como 100 ms; aquí igual
#define SLOW_DELAY_MS 100

// Se salta una serie de sub-bloques (cada uno: un byte con su tamaño y los datos; 0 = fin)
static int SkipSubBlocks(const unsigned char *d, int size, int pos)
{
    while (pos < size) {
        int n = d[pos++];
        if (n == 0) return pos;
        pos += n;
    }
    return -1;
}

int GifReadInfo(const unsigned char *d, int size, int *width, int *height, int *delaysMs, int max)
{
    if (size < 13 || (memcmp(d, "GIF87a", 6) != 0 && memcmp(d, "GIF89a", 6) != 0)) return 0;
    *width  = d[6] | (d[7] << 8);
    *height = d[8] | (d[9] << 8);
    int pos = 13;
    if (d[10] & 0x80) pos += 3 * (1 << ((d[10] & 0x07) + 1));   // paleta global

    int frames = 0, delay = 0;
    while (pos >= 0 && pos < size) {
        unsigned char block = d[pos++];
        if (block == 0x3B) break;                                // fin del archivo
        if (block == 0x21) {                                     // extensión
            if (pos >= size) return 0;
            unsigned char label = d[pos++];
            if (label == 0xF9 && pos + 4 < size && d[pos] >= 4)  // control gráfico: la duración
                delay = (d[pos + 2] | (d[pos + 3] << 8)) * 10;
            pos = SkipSubBlocks(d, size, pos);
        } else if (block == 0x2C) {                              // un fotograma
            if (pos + 9 > size) return 0;
            unsigned char flags = d[pos + 8];
            pos += 9;
            if (flags & 0x80) pos += 3 * (1 << ((flags & 0x07) + 1));   // paleta propia
            pos += 1;                                                    // tamaño mínimo de código LZW
            pos = SkipSubBlocks(d, size, pos);
            if (frames < max) delaysMs[frames] = (delay < MIN_DELAY_MS) ? SLOW_DELAY_MS : delay;
            frames++;
            delay = 0;
        } else {
            return frames;   // algo raro: lo leído hasta aquí vale
        }
    }
    return frames;
}
