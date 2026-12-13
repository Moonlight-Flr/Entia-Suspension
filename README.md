# Entia-Suspension

Extensión para [Entia](https://github.com/Moonlight-Flr/Entia), el editor de diagramas
entidad-relación.

- **GIF de inactividad**: tras 30 segundos sin usar el ratón ni el teclado en el ordenador, sale
  un GIF de la carpeta `gifs` hasta que se vuelve a usar. Aparece y desaparece con un fundido,
  centrado en el lienzo y con una sombra suave.
- **No suspender**: mientras Entia esté abierto, el ordenador no se suspende ni apaga la
  pantalla (lo mismo que hacen los reproductores de vídeo). Desactivado por defecto. Al
  desactivarlo o al cerrar Entia, todo vuelve a ser como antes.

## Botones

En la pestaña **Extensiones** de Entia, en el grupo «Suspensión»:

- **Activar**: enciende o apaga el GIF de inactividad (sin desinstalar la extensión). Apagado,
  el desplegable y el tamaño salen en gris.
- **No suspender**: no depende de «Activar»; funciona aunque el GIF esté apagado.
- **GIF** (desplegable): qué GIF sale.
  - **En orden**: todos, uno cada vez, por orden alfabético.
  - **Al azar**: todos, uno cada vez, al azar. No se repite ninguno hasta que hayan salido
    todos.
  - **Un solo GIF**: siempre el mismo. Al elegir esta opción se abre una ventana para escoger
    el GIF de la carpeta `gifs`. Si cierras esa ventana sin escoger, no cambia nada. Para
    cambiar de GIF, vuelve a elegir «Un solo GIF». Dejando el ratón encima del desplegable se
    ve cuál está escogido.
- **Tamaño inactivo** `[−] 50% [+]`: en % del lienzo (de 20 a 90); nunca se sale de él. Al
  pulsar − o + el GIF se ve al momento, para ver cómo queda, y se va 1,5 segundos después de la
  última pulsación.

Los ajustes (lo que está activado, el modo, el tamaño y el nombre del GIF escogido) se guardan
en el archivo `suspension.cfg`, dentro de la carpeta de la extensión. Los GIF no se guardan ahí:
siempre se leen de la carpeta `gifs`. Si añades GIF a esa carpeta con Entia abierto, se tienen
en cuenta la próxima vez que salga uno.

Funciona en Windows. En otros sistemas, el GIF sale tras 30 segundos sin usar Entia (no se
mira el resto del ordenador), y «No suspender» y «Un solo GIF» no están disponibles.

## Instalar

Necesita Entia 0.28 o posterior (por el desplegable).

1. Descarga el `.zip` de la última versión en
   [Releases](https://github.com/Moonlight-Flr/Entia-Suspension/releases). Trae
   `extension.dll` ya compilada y la carpeta `gifs` vacía.
2. Con Entia cerrado, copia la carpeta `suspension` dentro de la carpeta `extensiones` (junto a
   `Entia.exe`; si no existe, Entia la crea la primera vez que se abre):

```
extensiones/
    suspension/
        extension.dll
        gifs/            ← tus GIF (.gif)
```

3. Pon tus GIF en `gifs` y abre Entia. Los botones salen en la pestaña Extensiones, y la
   extensión aparece en Ayuda > Acerca de.

Para quitarla, borra la carpeta `suspension` (con Entia cerrado). No depende de ninguna otra
extensión.

## GIF

- Los que quieras (hasta 32). Nombres acabados en `.gif` (en minúsculas).
- **Límites** de cada GIF:

  | | Recomendado | Máximo |
  |---|---|---|
  | Tamaño | hasta 500 × 500 | 1000 × 1000 |
  | Fotogramas | — | los que quepan en 150 MB (como mucho 1000) |
  | Peso del archivo | — | 100 MB |

  - Entre 501 y 1000 de ancho o de alto, se **reduce** para que quepa en 500 × 500 (sin
    deformarlo) y sale un aviso abajo, una sola vez. Ejemplo: uno de 800 × 540 sale a 500 × 338.
  - **Fotogramas**: lo que gasta memoria es el tamaño por el número de fotogramas, así que el
    máximo depende del tamaño (ya reducido): 500 × 500 → 150 fotogramas; 400 × 300 → 312;
    500 × 338 → 221; 224 × 126 o menos → 1000.
  - Si se pasa de algún máximo, no se usa, y el aviso dice de cuál: «pesa 120 MB (máx. 100)»,
    «mide 1200 × 900 (máx. 1000 × 1000)», «tiene 200 fotogramas (máx. 150 con ese tamaño)», o
    los dos que sean («mide ... y tiene ...»). Si se pasa de los tres: «no cumple ninguna
    especificación». Si no es un GIF de verdad o está roto: «no es un GIF o está dañado».
  - Uno que no vale no se vuelve a intentar (hasta que cambie el archivo), y el siguiente se
    prueba al cabo de un segundo, para que dé tiempo a leer el aviso.
  - Si **ninguno** vale (o la carpeta está vacía), sale en su lugar un recuadro con el título
    «No hay GIF útiles» y una barra de carga animada.
  - **Cuántos fotogramas tiene un GIF**: si se pasa, lo dice el propio aviso. Si no, en
    [ezgif.com/split](https://ezgif.com/split) (lo separa en fotogramas y los cuenta) o
    abriéndolo con [GIMP](https://www.gimp.org/) (cada fotograma es una capa).
- Se prepara en segundo plano (en un hilo aparte, sin parar Entia), y se suelta en cuanto ya no
  se ve: solo hay uno en memoria cada vez (como mucho unos 150 MB), así que tener muchos en la
  carpeta no gasta más.
- **Derechos**: esta extensión no trae GIF. Los de internet (memes, Tenor, Giphy...) suelen
  tener dueño: úsalos solo para ti y no los subas ni los repartas. Por eso `.gitignore` deja
  fuera los `.gif`.

## Compilar

Igual que Entia: [MSYS2](https://www.msys2.org/) con UCRT64 (GCC, CMake y Ninja). Desde la
terminal UCRT64, en la carpeta del proyecto:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

Queda `build/extension.dll`. `src/entia_extension.h` es una copia del de Entia (versión 2 de la
interfaz de extensiones): si Entia lo cambia, hay que copiar el nuevo.

## Licencia

Software libre bajo la [licencia MIT](LICENSE). © 2026 Moonlight

La extensión no trae ningún GIF: los que pongas son cosa tuya (y de sus autores).
