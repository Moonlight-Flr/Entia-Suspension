// Suspensión — extensión para Entia
// © 2026 Moonlight
// SPDX-License-Identifier: MIT

#ifndef GIFANIM_H
#define GIFANIM_H

// Mostrar GIF de una carpeta, centrados en el lienzo de Entia, con fundido y sombra suave.
// Código común de las extensiones Agitar y Suspensión (cada una lleva su copia: así no
// dependen la una de la otra).
//
// Los GIF se preparan (descomprimen) en segundo plano, en un hilo aparte: así nunca se para
// Entia mientras tanto. En Windows se muestran en una ventanita propia (transparente, sin
// bordes y que no recibe clics), que se anima con su temporizador incluso mientras se arrastra
// la ventana de Entia; en otros sistemas los dibuja Entia (EntiaOverlay).
//
// Los lee gifdecode.c, con sus límites (peso, tamaño, fotogramas; ver gifdecode.h). Si uno se
// reduce, se avisa una vez; si uno no vale, se avisa de por qué, no se vuelve a intentar (salvo
// que cambie el archivo) y el siguiente se prueba al cabo de un segundo. Si no queda ninguno
// que valga, sale en su lugar un recuadro «No hay GIF útiles» con una barra de carga.

#include <stdbool.h>
#include <stddef.h>
#include "entia_extension.h"

// gifFolder: carpeta de los .gif (UTF-8, con separador al final). className: nombre único para
// la ventanita (cada extensión el suyo)
void GifAnimInit(const EntiaHost *host, const char *gifFolder, const wchar_t *className);
void GifAnimShutdown(void);

bool GifAnimHasGifs(void);
void GifAnimSetSizePercent(int percent);   // tamaño: % del lienzo (nunca se sale de él)

// Qué GIF sale. Por defecto se van turnando por orden alfabético; una extensión puede decidirlo
// ella con GifAnimSetChooser: una función que devuelve el número del que toca (0..Count-1),
// llamada cada vez que se prepara uno
int         GifAnimCount(void);
const char *GifAnimName(int index);           // (por orden alfabético)
int         GifAnimFind(const char *name);    // su número, o -1 si no está
void        GifAnimRescan(void);              // volver a mirar la carpeta (GIF nuevos o borrados)
const char *GifAnimRejectedWhy(const char *name);   // por qué no vale (o NULL si no se ha descartado)
void        GifAnimSetChooser(int (*choose)(void));

// Preparar el siguiente GIF en segundo plano (si no hay uno ya preparado o preparándose)
void GifAnimPrepare(void);
void GifAnimDropPrepared(void);            // soltar el preparado (si ya no hace falta)

// Mostrar el preparado: hold > 0 = durante esos segundos (y luego se va solo);
// hold = 0 = hasta GifAnimHide. Si aún no está listo, sale en cuanto lo esté
void GifAnimShow(double hold);
void GifAnimKeep(double hold);             // sigue (p. ej. sigue agitando): otros 'hold' segundos
                                           // (si se estaba yendo, vuelve a verse nítido)
// Vista previa (al cambiar el tamaño): sale el siguiente al momento, o sigue el que se ve,
// durante 'hold' segundos desde la última llamada. No se va por usar el ratón o el teclado
void GifAnimPreview(double hold);
bool GifAnimPreviewing(void);
void GifAnimHideOnActivity(bool on);       // irse en cuanto se use el ratón o el teclado
void GifAnimHide(void);                    // se va con un fundido
bool GifAnimShowing(void);                 // se ve (o va a verse en cuanto esté listo)

// En cada fotograma de Entia (dónde está el lienzo; fuera de Windows, también lo que dibujar)
void GifAnimFrame(const EntiaFrame *frame, EntiaOverlay *overlay);

// Para que la ventanita siga a la ventana de Entia cuando se mueve
void GifAnimReposition(void);

#endif
