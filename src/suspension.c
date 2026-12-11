// ============================================================================================
//  Extensión «Suspensión» para Entia
// ============================================================================================
//  - Tras un rato sin usar el ratón ni el teclado en el ordenador, sale un GIF de la carpeta
//    gifs (se van turnando) hasta que se vuelve a usar.
//  - «No suspender»: mientras Entia esté abierto, el ordenador no se suspende ni apaga la
//    pantalla (lo mismo que hacen los reproductores de vídeo).
//  En Opciones: «GIF inactivo», «No suspender» y «Tamaño inactivo» (en % del lienzo).
//  Lo que se elige se guarda en suspension.cfg, en la carpeta de la extensión.
//  La inactividad de todo el ordenador y «No suspender» son de Windows; en otros sistemas solo
//  se mira la inactividad dentro de Entia.

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "entia_extension.h"
#include "gifanim.h"

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
#endif

#define IDLE_AFTER    30.0   // segundos sin actividad para que salga el GIF
#define PREPARE_AFTER 25.0   // (se prepara un poco antes, en segundo plano)
#define PATH_MAX_LEN  1024

static const EntiaHost *host;

enum { TOGGLE_GIF, TOGGLE_KEEP_AWAKE, TOGGLE_COUNT };

static EntiaToggle toggles[TOGGLE_COUNT] = {
    [TOGGLE_GIF]        = { "GIF inactivo", "Mostrar un GIF tras 30 segundos sin usar el ratón ni el teclado (extensión Suspensión)", 1 },
    [TOGGLE_KEEP_AWAKE] = { "No suspender", "Evitar que el ordenador se suspenda o apague la pantalla mientras Entia esté abierto (extensión Suspensión)", 0 },
};
static EntiaNumber numbers[1] = {
    { "Tamaño inactivo", "Tamaño del GIF de inactividad, en % del lienzo: nunca se sale de él (mantener pulsado repite)",
      "%", 20, 90, 5, 50 },
};

// ---------- Sistema ----------

static double SystemIdleSeconds(void)
{
#if defined(_WIN32)
    LASTINPUTINFO info;
    info.cbSize = sizeof info;
    if (!GetLastInputInfo(&info)) return -1.0;
    return (double)(GetTickCount() - info.dwTime) / 1000.0;
#else
    return -1.0;   // (no se sabe: se mira dentro de Entia)
#endif
}

static void KeepAwake(bool on)
{
#if defined(_WIN32)
    SetThreadExecutionState(on ? (ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED) : ES_CONTINUOUS);
#else
    if (on) host->notice("«No suspender» por ahora solo funciona en Windows", 1);
#endif
}

// ---------- Configuración (suspension.cfg) ----------

static FILE *OpenConfig(const char *mode)
{
    char path[PATH_MAX_LEN];
    snprintf(path, sizeof path, "%ssuspension.cfg", host->folder);
#if defined(_WIN32)
    wchar_t wpath[PATH_MAX_LEN], wmode[8];
    if (!MultiByteToWideChar(CP_UTF8, 0, path, -1, wpath, PATH_MAX_LEN)) return NULL;
    if (!MultiByteToWideChar(CP_UTF8, 0, mode, -1, wmode, 8)) return NULL;
    return _wfopen(wpath, wmode);
#else
    return fopen(path, mode);
#endif
}

static void LoadConfig(void)
{
    FILE *f = OpenConfig("rb");
    if (f == NULL) return;
    char line[128], key[64];
    int  value;
    while (fgets(line, sizeof line, f) != NULL) {
        if (sscanf(line, " %63[^= ] = %d", key, &value) != 2) continue;
        if (strcmp(key, "gif_inactivo") == 0) toggles[TOGGLE_GIF].on        = value != 0;
        if (strcmp(key, "no_suspender") == 0) toggles[TOGGLE_KEEP_AWAKE].on = value != 0;
        if (strcmp(key, "tamano") == 0 && value >= numbers[0].min && value <= numbers[0].max) numbers[0].value = value;
    }
    fclose(f);
}

static void SaveConfig(void)
{
    FILE *f = OpenConfig("wb");
    if (f == NULL) return;
    fprintf(f, "# Extensión Suspensión de Entia (se puede borrar)\ngif_inactivo = %d\nno_suspender = %d\ntamano = %d\n",
            toggles[TOGGLE_GIF].on, toggles[TOGGLE_KEEP_AWAKE].on, numbers[0].value);
    fclose(f);
}

// ---------- Lo que Entia llama ----------

static double lastActivity = 0.0;   // (si el sistema no da la inactividad)

static void OnToggle(int index)
{
    if (index == TOGGLE_KEEP_AWAKE) KeepAwake(toggles[TOGGLE_KEEP_AWAKE].on);
    if (index == TOGGLE_GIF && !toggles[TOGGLE_GIF].on) { GifAnimHide(); GifAnimDropPrepared(); }
    SaveConfig();
}

static void OnNumber(int index)
{
    (void)index;
    GifAnimSetSizePercent(numbers[0].value);
    SaveConfig();
}

static void Frame(const EntiaFrame *f, EntiaOverlay *overlay)
{
    if (f->userActive) lastActivity = f->time;
    double idle = SystemIdleSeconds();
    if (idle < 0.0) idle = f->time - lastActivity;

    if (toggles[TOGGLE_GIF].on) {
        if (idle >= PREPARE_AFTER) GifAnimPrepare();                    // en segundo plano
        if (idle >= IDLE_AFTER && !GifAnimShowing()) GifAnimShow(0.0);   // hasta que haya actividad
        if (idle < PREPARE_AFTER && !GifAnimShowing()) GifAnimDropPrepared();
    }
    GifAnimFrame(f, overlay);   // (se va solo en cuanto hay actividad: GifAnimHideOnActivity)
}

static void Shutdown(void)
{
    GifAnimShutdown();
    KeepAwake(false);   // al cerrar Entia, el sistema vuelve a lo de siempre
}

static const EntiaExtension EXTENSION = {
    .api         = ENTIA_EXTENSION_API,
    .name        = "Suspensión",
    .version     = "1.0",
    .author      = "Moonlight",
    .description = "Un GIF tras un rato de inactividad, y opción para que el ordenador no se suspenda",
    .toggles     = toggles,
    .toggleCount = TOGGLE_COUNT,
    .onToggle    = OnToggle,
    .numbers     = numbers,
    .numberCount = 1,
    .onNumber    = OnNumber,
    .frame       = Frame,
    .shutdown    = Shutdown,
};

ENTIA_EXPORT const EntiaExtension *EntiaExtensionLoad(const EntiaHost *h)
{
    if (h == NULL || h->api != ENTIA_EXTENSION_API) return NULL;
    host = h;
    LoadConfig();
    char gifs[PATH_MAX_LEN];
#if defined(_WIN32)
    snprintf(gifs, sizeof gifs, "%sgifs\\", h->folder);
#else
    snprintf(gifs, sizeof gifs, "%sgifs/", h->folder);
#endif
    GifAnimInit(h, gifs, L"EntiaSuspensionGif");
    GifAnimSetSizePercent(numbers[0].value);
    GifAnimHideOnActivity(true);
#if defined(_WIN32)
    if (toggles[TOGGLE_KEEP_AWAKE].on) KeepAwake(true);
#endif
    return &EXTENSION;
}
