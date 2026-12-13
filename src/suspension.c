// Suspensión — extensión para Entia
// © 2026 Moonlight
// SPDX-License-Identifier: MIT

// ============================================================================================
//  Extensión «Suspensión» para Entia
// ============================================================================================
//  - Tras un rato sin usar el ratón ni el teclado en el ordenador, sale un GIF de la carpeta
//    gifs hasta que se vuelve a usar.
//  - Qué GIF sale: todos por turnos (por orden alfabético o al azar, sin repetir hasta que
//    hayan salido todos) o siempre uno, elegido de la carpeta gifs.
//  - «No suspender»: mientras Entia esté abierto, el ordenador no se suspende ni apaga la
//    pantalla (lo mismo que hacen los reproductores de vídeo).
//  En la pestaña Extensiones de Entia: «Activar» (el GIF), «No suspender», el desplegable
//  «GIF» (En orden / Al azar / Un solo GIF) y «Tamaño inactivo» (al cambiarlo se ve el GIF un
//  momento, para ver cómo queda). Con «Activar» apagado, el desplegable y el tamaño salen en
//  gris; «No suspender» no depende de él.
//  Lo que se elige se guarda en suspension.cfg, en la carpeta de la extensión.
//  La inactividad de todo el ordenador, elegir el GIF y «No suspender» son de Windows; en otros
//  sistemas solo se mira la inactividad dentro de Entia (y salen todos por turnos).

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "entia_extension.h"
#include "gifanim.h"

#if defined(_WIN32)
    #define WIN32_LEAN_AND_MEAN
    #include <windows.h>
    #include <commdlg.h>
#endif

#define IDLE_AFTER    30.0   // segundos sin actividad para que salga el GIF
#define PREPARE_AFTER 25.0   // (se prepara un poco antes, en segundo plano)
#define PREVIEW_HOLD  1.5    // al cambiar el tamaño, el GIF se ve hasta 1,5 s después de la última pulsación
#define PATH_MAX_LEN  1024
#define NAME_LEN      128
#define BAG_MAX       64

static const EntiaHost *host;
static char gifFolder[PATH_MAX_LEN];

enum { TOGGLE_GIF, TOGGLE_KEEP_AWAKE, TOGGLE_COUNT };
enum { MODE_ORDER, MODE_RANDOM, MODE_ONE, MODE_COUNT };   // opciones del desplegable «GIF»

static EntiaToggle toggles[TOGGLE_COUNT] = {
    [TOGGLE_GIF]        = { "Activar", "Mostrar un GIF tras 30 segundos sin usar el ratón ni el teclado", 1 },
    [TOGGLE_KEEP_AWAKE] = { "No suspender", "Evitar que el ordenador se suspenda o apague la pantalla mientras Entia esté abierto", 0 },
};

static char modeTooltip[NAME_LEN + 300];   // (dice qué GIF está elegido: cambia sobre la marcha)
static const char *const MODE_NAMES[MODE_COUNT] = { "En orden", "Al azar", "Un solo GIF" };
static EntiaChoice choices[1] = {
    { "GIF", modeTooltip, MODE_NAMES, MODE_COUNT, MODE_ORDER },
};
#define MODE (choices[0].selected)
static EntiaNumber numbers[1] = {
    { "Tamaño inactivo", "Tamaño del GIF de inactividad, en % del lienzo: nunca se sale de él (mantener pulsado repite)",
      "%", 20, 90, 5, 50 },
};

static char chosen[NAME_LEN];      // el GIF de «Un solo GIF» (nombre dentro de gifs)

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

static void UpdateModeTooltip(void)
{
    if (MODE == MODE_ONE && chosen[0] != '\0')
        snprintf(modeTooltip, sizeof modeTooltip,
                 "Qué GIF sale: siempre «%.100s». Para cambiarlo, vuelve a elegir «Un solo GIF»", chosen);
    else
        snprintf(modeTooltip, sizeof modeTooltip,
                 "Qué GIF sale. En orden: todos, por orden alfabético. Al azar: todos, sin repetir hasta que "
                 "hayan salido todos. Un solo GIF: siempre el mismo, elegido de la carpeta gifs");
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
    char line[NAME_LEN + 64], key[64];
    int  value;
    while (fgets(line, sizeof line, f) != NULL) {
        line[strcspn(line, "\r\n")] = '\0';
        if (strncmp(line, "gif_elegido = ", 14) == 0) { snprintf(chosen, sizeof chosen, "%.127s", line + 14); continue; }
        if (sscanf(line, " %63[^= ] = %d", key, &value) != 2) continue;
        if (strcmp(key, "gif_inactivo") == 0) toggles[TOGGLE_GIF].on        = value != 0;
        if (strcmp(key, "no_suspender") == 0) toggles[TOGGLE_KEEP_AWAKE].on = value != 0;
        if (strcmp(key, "modo") == 0 && value >= 0 && value < MODE_COUNT) MODE = value;
        if (strcmp(key, "al_azar") == 0 && value != 0 && MODE == MODE_ORDER) MODE = MODE_RANDOM;   // (de la 1.1)
        if (strcmp(key, "un_solo_gif") == 0 && value != 0) MODE = MODE_ONE;
        if (strcmp(key, "tamano") == 0 && value >= numbers[0].min && value <= numbers[0].max) numbers[0].value = value;
    }
    fclose(f);
    if (chosen[0] == '\0' && MODE == MODE_ONE) MODE = MODE_ORDER;   // (sin GIF elegido no tiene sentido)
}

static void SaveConfig(void)
{
    FILE *f = OpenConfig("wb");
    if (f == NULL) return;
    fprintf(f, "# Extensión Suspensión de Entia (se puede borrar)\n"
               "gif_inactivo = %d\nno_suspender = %d\nmodo = %d\ntamano = %d\ngif_elegido = %s\n",
            toggles[TOGGLE_GIF].on, toggles[TOGGLE_KEEP_AWAKE].on, MODE, numbers[0].value, chosen);
    fclose(f);
}

// ---------- Qué GIF toca ----------
// 'candidate' es el que saldrá la próxima vez: se elige al prepararlo y solo se da por "salido"
// cuando de verdad se ve. Así, si se prepara pero no llega a salir (se movió el ratón antes de
// los 30 segundos), la próxima vez se prepara el mismo y no se salta ninguno

static char lastShown[NAME_LEN];    // el último que salió
static char candidate[NAME_LEN];    // el que toca ("" = aún sin elegir)
static char bag[BAG_MAX][NAME_LEN]; // al azar: los que faltan por salir en esta vuelta
static int  bagCount = 0;

static void Swap(char *a, char *b)
{
    char tmp[NAME_LEN];
    memcpy(tmp, a, NAME_LEN);
    memcpy(a, b, NAME_LEN);
    memcpy(b, tmp, NAME_LEN);
}

static void RefillBag(void)
{
    int n = GifAnimCount();
    if (n > BAG_MAX) n = BAG_MAX;
    bagCount = 0;
    for (int i = 0; i < n; i++) snprintf(bag[bagCount++], NAME_LEN, "%.127s", GifAnimName(i));
    for (int i = bagCount - 1; i > 0; i--) Swap(bag[i], bag[rand() % (i + 1)]);   // barajar
    // Que la vuelta nueva no empiece por el último que salió (se saca del final)
    if (bagCount > 1 && strcmp(bag[bagCount - 1], lastShown) == 0) Swap(bag[0], bag[bagCount - 1]);
}

static void SetCandidate(const char *name) { snprintf(candidate, sizeof candidate, "%.127s", name); }

static void PickNext(void)
{
    int n = GifAnimCount();
    candidate[0] = '\0';
    if (n == 0) return;

    if (MODE == MODE_ONE && GifAnimFind(chosen) >= 0) {   // siempre el mismo
        SetCandidate(chosen);
        return;
    }
    if (MODE == MODE_RANDOM) {   // al azar, sin repetir hasta que salgan todos
        for (int round = 0; round < 2; round++) {
            while (bagCount > 0) {
                const char *name = bag[--bagCount];
                if (GifAnimFind(name) >= 0) { SetCandidate(name); return; }
            }
            RefillBag();
        }
        return;
    }
    // Por orden alfabético: el siguiente al último que salió (y después, otra vez el primero)
    for (int i = 0; i < n; i++)
        if (strcmp(GifAnimName(i), lastShown) > 0) { SetCandidate(GifAnimName(i)); return; }
    SetCandidate(GifAnimName(0));
}

static int ChooseGif(void)   // (lo llama gifanim cada vez que prepara uno)
{
    if (candidate[0] == '\0' || GifAnimFind(candidate) < 0) PickNext();
    int index = GifAnimFind(candidate);
    return index >= 0 ? index : 0;
}

static void ResetChoice(void)
{
    candidate[0] = '\0';
    bagCount     = 0;
    GifAnimDropPrepared();
}

// ---------- Elegir el GIF (ventana Abrir de Windows, en la carpeta gifs) ----------

static bool ChooseFromFolder(void)
{
#if defined(_WIN32)
    wchar_t dir[PATH_MAX_LEN], file[PATH_MAX_LEN] = L"";
    if (!MultiByteToWideChar(CP_UTF8, 0, gifFolder, -1, dir, PATH_MAX_LEN)) return false;
    size_t len = wcslen(dir);
    if (len > 0 && (dir[len - 1] == L'\\' || dir[len - 1] == L'/')) dir[--len] = L'\0';
    CreateDirectoryW(dir, NULL);   // (por si aún no existe)

    OPENFILENAMEW ofn = { 0 };
    ofn.lStructSize     = sizeof ofn;
    ofn.hwndOwner       = (HWND)host->window;
    ofn.lpstrFilter     = L"GIF (*.gif)\0*.gif\0";
    ofn.lpstrFile       = file;
    ofn.nMaxFile        = PATH_MAX_LEN;
    ofn.lpstrInitialDir = dir;
    ofn.lpstrTitle      = L"Elegir el GIF de inactividad (de la carpeta gifs)";
    ofn.Flags           = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;
    if (!GetOpenFileNameW(&ofn)) return false;   // cancelado

    // Tiene que estar en la carpeta gifs de la extensión (es donde se buscan)
    wchar_t *slash = wcsrchr(file, L'\\');
    if (slash == NULL) return false;
    *slash = L'\0';
    if (_wcsicmp(file, dir) != 0) {
        host->notice("Ese GIF no está en la carpeta gifs de la extensión: cópialo ahí y vuelve a elegirlo", 1);
        return false;
    }
    char name[NAME_LEN];
    if (!WideCharToMultiByte(CP_UTF8, 0, slash + 1, -1, name, sizeof name, NULL, NULL)) return false;
    GifAnimRescan();   // (puede que lo acaben de poner)
    if (GifAnimFind(name) < 0) {
        char text[NAME_LEN + 260];
        const char *why = GifAnimRejectedWhy(name);
        if (why != NULL) snprintf(text, sizeof text, "«%.100s» no se puede usar: %.200s", name, why);
        else             snprintf(text, sizeof text, "«%.100s» no se puede usar (el nombre debe acabar en .gif, en minúsculas)", name);
        host->notice(text, 1);
        return false;
    }
    snprintf(chosen, sizeof chosen, "%s", name);
    return true;
#else
    host->notice("Elegir un GIF por ahora solo funciona en Windows", 1);
    return false;
#endif
}

// ---------- Lo que Entia llama ----------

static double lastActivity = 0.0;    // (si el sistema no da la inactividad)
static bool   wasShowing   = false;
static bool   preparePhase = false;  // ya pasó el rato de preparar (se mira la carpeta una vez)

static void OnToggle(int index)
{
    if (index == TOGGLE_KEEP_AWAKE) KeepAwake(toggles[TOGGLE_KEEP_AWAKE].on);
    if (index == TOGGLE_GIF && !toggles[TOGGLE_GIF].on) { GifAnimHide(); GifAnimDropPrepared(); }
    SaveConfig();
}

// Desplegable «GIF». «Un solo GIF» abre la ventana de elegir: si se cancela, se rechaza (la
// lista sigue abierta y se queda lo que había). Elegirlo otra vez sirve para cambiar de GIF
static int OnChoice(int index, int option)
{
    (void)index;
    if (option == MODE_ONE) {
        if (!ChooseFromFolder()) return 0;
        char text[NAME_LEN + 40];
        snprintf(text, sizeof text, "Saldrá siempre «%.100s»", chosen);
        host->notice(text, 0);
    } else if (option != MODE) {
        host->notice(option == MODE_RANDOM ? "Saldrán todos los GIF, al azar" : "Saldrán todos los GIF, por orden", 0);
    }
    MODE = option;   // (Entia también lo hace al aceptar; aquí, para guardarlo ya)
    UpdateModeTooltip();
    ResetChoice();
    SaveConfig();
    return 1;
}

static void OnNumber(int index)
{
    (void)index;
    GifAnimSetSizePercent(numbers[0].value);
    GifAnimPreview(PREVIEW_HOLD);   // para ver cómo queda
    SaveConfig();
}

// El desplegable y el tamaño son del GIF: sin él, en gris. «No suspender» va aparte
static int IsEnabled(int kind, int index)
{
    (void)index;
    return kind == ENTIA_CONTROL_TOGGLE || toggles[TOGGLE_GIF].on;
}

static void Frame(const EntiaFrame *f, EntiaOverlay *overlay)
{
    if (f->userActive) lastActivity = f->time;
    double idle = SystemIdleSeconds();
    if (idle < 0.0) idle = f->time - lastActivity;

    if (toggles[TOGGLE_GIF].on) {
        bool showing = GifAnimShowing();
        if (idle < PREPARE_AFTER) preparePhase = false;
        if (idle >= PREPARE_AFTER && !preparePhase) {   // una vez por rato: por si hay GIF nuevos
            preparePhase = true;
            if (!showing) GifAnimRescan();
        }
        if (idle >= PREPARE_AFTER && !showing) GifAnimPrepare();                // en segundo plano
        if (idle >= IDLE_AFTER && !showing)    GifAnimShow(0.0);   // hasta que haya actividad
        if (idle < PREPARE_AFTER && !showing)  GifAnimDropPrepared();
        showing = GifAnimShowing();
        if (showing && !wasShowing && !GifAnimPreviewing()) {   // ha empezado a salir: ese ya ha salido
                                                                // (la vista previa no cuenta)
            snprintf(lastShown, sizeof lastShown, "%s", candidate);
            candidate[0] = '\0';
        }
        wasShowing = showing;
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
    .version     = "1.2",
    .author      = "Moonlight",
    .description = "Un GIF tras un rato de inactividad (uno elegido, o todos por orden o al azar), y opción para que el ordenador no se suspenda",
    .toggles     = toggles,
    .toggleCount = TOGGLE_COUNT,
    .onToggle    = OnToggle,
    .numbers     = numbers,
    .numberCount = 1,
    .onNumber    = OnNumber,
    .frame       = Frame,
    .shutdown    = Shutdown,
    .choices     = choices,
    .choiceCount = 1,
    .onChoice    = OnChoice,
    .isEnabled   = IsEnabled,
};

ENTIA_EXPORT const EntiaExtension *EntiaExtensionLoad(const EntiaHost *h)
{
    if (h == NULL || h->api < ENTIA_EXTENSION_API) return NULL;   // (Entia anterior a la 0.28: sin desplegables)
    host = h;
    srand((unsigned)time(NULL));
    LoadConfig();
    UpdateModeTooltip();
#if defined(_WIN32)
    snprintf(gifFolder, sizeof gifFolder, "%sgifs\\", h->folder);
#else
    snprintf(gifFolder, sizeof gifFolder, "%sgifs/", h->folder);
#endif
    GifAnimInit(h, gifFolder, L"EntiaSuspensionGif");
    GifAnimSetChooser(ChooseGif);
    GifAnimSetSizePercent(numbers[0].value);
    GifAnimHideOnActivity(true);
#if defined(_WIN32)
    if (toggles[TOGGLE_KEEP_AWAKE].on) KeepAwake(true);
#endif
    return &EXTENSION;
}
