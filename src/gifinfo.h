// Suspensión — extensión para Entia
// © 2026 Moonlight
// SPDX-License-Identifier: MIT

#ifndef GIFINFO_H
#define GIFINFO_H

// Lee de un GIF (sin descomprimirlo) su tamaño, cuántos fotogramas tiene y cuánto dura cada
// uno. raylib carga los fotogramas pero no sus duraciones, y sin ellas unos GIF irían rápidos
// y otros lentos. Devuelve el número de fotogramas (0 si no es un GIF válido); de las
// duraciones (en milisegundos) rellena como mucho 'max'
int GifReadInfo(const unsigned char *data, int size, int *width, int *height, int *delaysMs, int max);

#endif
