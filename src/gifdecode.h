// Suspensión — extensión para Entia
// © 2026 Moonlight
// SPDX-License-Identifier: MIT

#ifndef GIFDECODE_H
#define GIFDECODE_H

// Decodificador de GIF propio: lee el archivo poco a poco y descomprime los fotogramas uno a
// uno, reduciendo cada uno al momento si hace falta. Así nunca se tiene en memoria el GIF entero
// a su tamaño original (raylib lo descomprimía todo de golpe).
//
// Límites (un GIF que pase alguno no se carga y se dice cuál):
#define GIF_MAX_FILE_MB   100      // peso del archivo
#define GIF_MAX_SIDE      1000     // ancho y alto como mucho
#define GIF_MAX_MEMORY_MB 150      // fotogramas: tantos como quepan en esto, ya reducidos...
#define GIF_MAX_FRAMES    1000     // ...y nunca más de estos
// Y uno más grande de GIF_FIT_SIDE × GIF_FIT_SIDE (sin pasar de los límites) se reduce para que
// quepa ahí, sin deformarlo. Ejemplos del máximo de fotogramas: 500 × 500 → 150;
// 400 × 300 → 312; 224 × 126 → 1000
#define GIF_FIT_SIDE      500

// Por qué no se puede usar (se pueden juntar varios)
#define GIF_PROBLEM_FILE    1   // pesa más de GIF_MAX_FILE_MB
#define GIF_PROBLEM_SIZE    2   // mide más de GIF_MAX_SIDE
#define GIF_PROBLEM_FRAMES  4   // tiene más fotogramas de los que caben (ver maxFrames)
#define GIF_PROBLEM_BROKEN  8   // no es un GIF o está dañado

typedef struct {
    unsigned char *pixels;        // todos los fotogramas seguidos, RGBA (se libera con free)
    int            width, height; // tamaño de cada fotograma (ya reducido, si se redujo)
    int            frameCount;
    int            delays[GIF_MAX_FRAMES];   // duración de cada uno, en milisegundos
    // Lo que tenía el archivo (para los avisos)
    int            sourceWidth, sourceHeight, sourceFrames;
    int            maxFrames;     // los fotogramas que se permiten con su tamaño
    double         fileMB;
    int            rescaled;      // 1 si se ha reducido
} GifData;

// Carga el GIF de 'path' (ruta UTF-8). Devuelve 0 si todo bien, o los GIF_PROBLEM_... que haya
// (entonces 'out' no tiene píxeles, pero sí lo que se sabe del archivo). Se puede llamar desde
// un hilo aparte: no usa nada compartido
int  GifDecodeFile(const char *path, GifData *out);
void GifDataFree(GifData *g);

// Máximo de fotogramas para un GIF que, ya reducido, mide width × height
int  GifMaxFrames(int width, int height);

#endif
