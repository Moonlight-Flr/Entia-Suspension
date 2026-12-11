# Suspensión — extensión para Entia

- **GIF de inactividad**: tras 30 segundos sin usar el ratón ni el teclado en el ordenador, sale
  un GIF de la carpeta `gifs` hasta que se vuelve a usar. Si hay varios, se van turnando (por
  orden alfabético). Aparece y desaparece con un fundido, centrado en el lienzo y con una
  sombra suave.
- **No suspender**: mientras Entia esté abierto, el ordenador no se suspende ni apaga la
  pantalla (lo mismo que hacen los reproductores de vídeo). Desactivado por defecto. Al
  desactivarlo o al cerrar Entia, todo vuelve a ser como antes.

En la pestaña **Opciones** de Entia: **GIF inactivo**, **No suspender** y **Tamaño inactivo**
`[−] 50% [+]` (en % del lienzo, de 20 a 90; nunca se sale del lienzo). Se guardan en
`suspension.cfg`, dentro de la carpeta de la extensión.

La inactividad de todo el ordenador y «No suspender» son de Windows; en otros sistemas solo se
mira la inactividad dentro de Entia.

## Instalar

Con Entia cerrado, copiar en la carpeta `extensiones` (junto a `Entia.exe`):

```
extensiones/
    suspension/
        extension.dll    (de build/, después de compilar)
        gifs/            ← tus GIF (.gif)
```

Para quitarla, borrar la carpeta `suspension` (con Entia cerrado). No depende de ninguna otra
extensión.

## GIF

- Los que quieras. Nombres acabados en `.gif` (en minúsculas).
- Uno que ocuparía más de 100 MB en memoria no se carga (sale un aviso). Se prepara en segundo
  plano unos segundos antes de salir, y se suelta en cuanto ya no se ve.
- **Derechos**: esta extensión no trae GIF. Los de internet suelen tener dueño: úsalos solo
  para ti y no los subas ni los repartas. Por eso `.gitignore` deja fuera los `.gif`.

## Compilar

Proyecto aparte (CMake + MinGW, igual que Entia). Queda `build/extension.dll`.
Necesita `src/entia_extension.h` de Entia (versión 1 de la interfaz de extensiones).
