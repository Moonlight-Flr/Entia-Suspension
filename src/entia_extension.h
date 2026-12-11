#ifndef ENTIA_EXTENSION_H
#define ENTIA_EXTENSION_H

// ============================================================================================
//  Extensiones de Entia: interfaz pública (versión 1)
// ============================================================================================
//
// Una extensión es una biblioteca (.dll en Windows, .so en Linux) en su propia carpeta:
//
//     Entia.exe
//     extensiones/
//         <nombre>/
//             extension.dll      ← la biblioteca
//             ...                ← lo que necesite (imágenes, configuración...)
//
// Al arrancar, Entia carga cada una y llama a su única función exportada, EntiaExtensionLoad,
// que devuelve la descripción de la extensión (nombre, interruptores, funciones). Sin la
// carpeta "extensiones", Entia funciona igual.
//
// Una extensión es código que se ejecuta dentro de Entia: solo deben instalarse las de quien
// uno se fía. Si una extensión falla, puede cerrar Entia.
//
// Este archivo es lo único que una extensión necesita de Entia: se copia tal cual en su
// proyecto. Solo usa C estándar (sin raylib ni nada de Entia).

#ifdef __cplusplus
extern "C" {
#endif

#define ENTIA_EXTENSION_API 1   // versión de esta interfaz

#if defined(_WIN32)
    #define ENTIA_EXPORT __declspec(dllexport)
#else
    #define ENTIA_EXPORT __attribute__((visibility("default")))
#endif

// ---------- Lo que Entia ofrece a la extensión ----------
typedef struct EntiaHost {
    int         api;            // ENTIA_EXTENSION_API con la que se compiló Entia
    const char *appVersion;     // "0.18"...
    const char *folder;         // carpeta de la extensión (UTF-8, con separador al final)
    void       *window;         // ventana principal (en Windows, su HWND)

    // Aviso abajo en el lienzo (warning: 0 = ✓ verde, 1 = triángulo ámbar)
    void (*notice)(const char *text, int warning);

    // Carga una imagen animada (GIF) o fija (PNG...) de un archivo (ruta UTF-8): todos los
    // fotogramas seguidos, cada uno de width*height píxeles RGBA de 8 bits. NULL si no se puede.
    // Se libera con freeImage
    unsigned char *(*loadImage)(const char *path, int *width, int *height, int *frames);
    void (*freeImage)(unsigned char *pixels);
} EntiaHost;

// ---------- Lo que la extensión recibe en cada fotograma ----------
typedef struct EntiaFrame {
    double time;          // segundos desde que se abrió Entia
    float  dt;            // segundos desde el fotograma anterior
    int    windowWidth;   // tamaño de la ventana de Entia
    int    windowHeight;
    int    userActive;    // 1 si en este fotograma se ha usado el ratón o el teclado en Entia
    int    canvasX, canvasY;            // zona del lienzo dentro de la ventana (píxeles de la
    int    canvasWidth, canvasHeight;   // zona de cliente, desde su esquina de arriba a la izquierda)
} EntiaFrame;

// Imagen que la extensión quiere mostrar en el centro del lienzo (encima de todo, sin tapar
// los clics), con una sombra suave. Nunca se sale del lienzo: si no cabe, se reduce
typedef struct EntiaOverlay {
    const unsigned char *pixels;   // RGBA 8 bits, width*height*4 bytes; NULL = no mostrar nada
    int          width, height;
    unsigned int serial;           // cambiarlo cada vez que cambien los píxeles
    float        alpha;            // 0..1 (para aparecer y desaparecer poco a poco)
    int          drawWidth;        // tamaño en pantalla (0 = el de la imagen)
    int          drawHeight;
} EntiaOverlay;

// Interruptor que aparece en la pestaña Opciones. Entia cambia 'on' al pulsarlo y avisa con
// onToggle (la extensión decide qué hacer y si lo guarda)
typedef struct EntiaToggle {
    const char *label;     // corto (cabe en un botón)
    const char *tooltip;   // ayuda al dejar el ratón encima
    int         on;
} EntiaToggle;

#define ENTIA_MAX_TOGGLES 4   // por extensión

// Ajuste numérico en la pestaña Opciones: su nombre y debajo  [−] valor [+]  (mantener
// pulsado repite). Entia cambia 'value' (dentro de min..max, de step en step) y avisa con
// onNumber
typedef struct EntiaNumber {
    const char *label;     // corto ("Tamaño")
    const char *tooltip;
    const char *suffix;    // lo que va detrás del valor ("%", " s"...; puede ser "")
    int         min, max, step;
    int         value;
} EntiaNumber;

#define ENTIA_MAX_NUMBERS 2   // por extensión

// ---------- La extensión ----------
typedef struct EntiaExtension {
    int          api;           // ENTIA_EXTENSION_API con la que se compiló la extensión
    const char  *name;          // "Agitar"
    const char  *version;       // "1.0"
    const char  *author;
    const char  *description;   // una frase (sale en Ayuda > Acerca de)

    EntiaToggle *toggles;       // sus interruptores (o NULL)
    int          toggleCount;   // como mucho ENTIA_MAX_TOGGLES
    void (*onToggle)(int index);

    EntiaNumber *numbers;       // sus ajustes numéricos (o NULL)
    int          numberCount;   // como mucho ENTIA_MAX_NUMBERS
    void (*onNumber)(int index);

    // Cada fotograma (puede ser NULL). Si quiere mostrar una imagen, rellena 'overlay'
    // (Entia lo deja vacío antes de llamar)
    void (*frame)(const EntiaFrame *frame, EntiaOverlay *overlay);

    // Al cerrar Entia (puede ser NULL): liberar lo suyo y dejar el sistema como estaba
    void (*shutdown)(void);
} EntiaExtension;

// La única función que exporta la biblioteca. Devuelve NULL si no puede funcionar
typedef const EntiaExtension *(*EntiaExtensionLoadFn)(const EntiaHost *host);
#define ENTIA_EXTENSION_ENTRY "EntiaExtensionLoad"

#ifdef __cplusplus
}
#endif

#endif
