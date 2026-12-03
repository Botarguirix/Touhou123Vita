/* Plataforma de PC (depuración): SDL2 + OpenGL de función fija. */
#define SDL_MAIN_HANDLED
#include <SDL2/SDL.h>
#include "plat.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int plat_screen_w = 960, plat_screen_h = 544;
static SDL_Window *window;
static SDL_GLContext context;
static SDL_AudioDeviceID audio_dev;
static plat_audio_fill audio_fill;
static char data_dir[512];

int plat_init(void) {
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER | SDL_INIT_TIMER)) return -1;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    window = SDL_CreateWindow("th123 nativo (PC)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                              plat_screen_w, plat_screen_h, SDL_WINDOW_OPENGL);
    if (!window) return -1;
    context = SDL_GL_CreateContext(window);
    if (!context) return -1;
    SDL_GL_SetSwapInterval(getenv("NT_NOVSYNC") ? 0 : 1);
    return 0;
}

void plat_shutdown(void) {
    plat_audio_stop();
    if (context) SDL_GL_DeleteContext(context);
    if (window) SDL_DestroyWindow(window);
    SDL_Quit();
}

static SDL_GameController *pads[2];
/* P1: teclado (flechas, Z X C A, Q W) o el 1.er mando si hay dos; P2: el mando (o el 2.º) o el teclado
   alternativo (I K J L, U O P ;, 7 9) */
int plat_pump2(uint32_t *b1, uint32_t *b2) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        if (e.type == SDL_QUIT) return 0;
        if (e.type == SDL_CONTROLLERDEVICEADDED) for (int i = 0; i < 2; i++) if (!pads[i]) { pads[i] = SDL_GameControllerOpen(e.cdevice.which); break; }
    }
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    uint32_t b = 0, c = 0;
    if (k[SDL_SCANCODE_UP]) b |= BTN_UP;
    if (k[SDL_SCANCODE_DOWN]) b |= BTN_DOWN;
    if (k[SDL_SCANCODE_LEFT]) b |= BTN_LEFT;
    if (k[SDL_SCANCODE_RIGHT]) b |= BTN_RIGHT;
    if (k[SDL_SCANCODE_Z]) b |= BTN_A;
    if (k[SDL_SCANCODE_X]) b |= BTN_B;
    if (k[SDL_SCANCODE_C]) b |= BTN_C;
    if (k[SDL_SCANCODE_A]) b |= BTN_D;
    if (k[SDL_SCANCODE_Q]) b |= BTN_L;
    if (k[SDL_SCANCODE_W]) b |= BTN_R;
    if (k[SDL_SCANCODE_RETURN]) b |= BTN_START;
    if (k[SDL_SCANCODE_BACKSPACE]) b |= BTN_SELECT;
    if (k[SDL_SCANCODE_I]) c |= BTN_UP;
    if (k[SDL_SCANCODE_K]) c |= BTN_DOWN;
    if (k[SDL_SCANCODE_J]) c |= BTN_LEFT;
    if (k[SDL_SCANCODE_L]) c |= BTN_RIGHT;
    if (k[SDL_SCANCODE_U]) c |= BTN_A;
    if (k[SDL_SCANCODE_O]) c |= BTN_B;
    if (k[SDL_SCANCODE_P]) c |= BTN_C;
    if (k[SDL_SCANCODE_SEMICOLON]) c |= BTN_D;
    if (k[SDL_SCANCODE_7]) c |= BTN_L;
    if (k[SDL_SCANCODE_9]) c |= BTN_R;
    for (int i = 0; i < 2; i++) {
        SDL_GameController *g = pads[i];
        if (!g) continue;
        uint32_t m = 0;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_UP) || SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTY) < -16000) m |= BTN_UP;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_DOWN) || SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTY) > 16000) m |= BTN_DOWN;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_LEFT) || SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTX) < -16000) m |= BTN_LEFT;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || SDL_GameControllerGetAxis(g, SDL_CONTROLLER_AXIS_LEFTX) > 16000) m |= BTN_RIGHT;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_X)) m |= BTN_A;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_A)) m |= BTN_B;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_B)) m |= BTN_C;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_Y)) m |= BTN_D;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_LEFTSHOULDER)) m |= BTN_L;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER)) m |= BTN_R;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_START)) m |= BTN_START;
        if (SDL_GameControllerGetButton(g, SDL_CONTROLLER_BUTTON_BACK)) m |= BTN_SELECT;
        if (pads[1] && i == 0) b |= m; else c |= m; /* con dos mandos, el 1.º es del P1 */
    }
    *b1 = b;
    if (b2) *b2 = c;
    return !k[SDL_SCANCODE_ESCAPE];
}
int plat_pump(uint32_t *buttons) { return plat_pump2(buttons, NULL); }

void plat_swap(void) { SDL_GL_SwapWindow(window); }
uint64_t plat_us(void) {
    static uint64_t freq;
    if (!freq) freq = SDL_GetPerformanceFrequency();
    uint64_t c = SDL_GetPerformanceCounter();
    return c / freq * 1000000u + c % freq * 1000000u / freq;
}
void plat_sleep_us(uint32_t us) { SDL_Delay(us / 1000); }

const char *plat_data_dir(void) {
    if (data_dir[0]) return data_dir;
    const char *env = getenv("NT_DATA");
    static const char *tries[] = {"artifacts/vitafs/ux0/data/touhou123vita", "original",
                                  "../artifacts/vitafs/ux0/data/touhou123vita", "../original",
                                  "../../original", "../../../original", NULL};
    if (env) { snprintf(data_dir, sizeof data_dir, "%s", env); return data_dir; }
    for (int i = 0; tries[i]; i++) {
        char p[600];
        snprintf(p, sizeof p, "%s/th123a.dat", tries[i]);
        FILE *f = fopen(p, "rb");
        if (f) { fclose(f); snprintf(data_dir, sizeof data_dir, "%s", tries[i]); return data_dir; }
    }
    snprintf(data_dir, sizeof data_dir, ".");
    return data_dir;
}
#include <direct.h>
void plat_mkdir(const char *path) { _mkdir(path); }
const char *plat_log_path(void) { return "native-log.txt"; }
void plat_info(char *out, int size) {
    snprintf(out, (size_t)size, "PC: SDL %d.%d.%d", SDL_MAJOR_VERSION, SDL_MINOR_VERSION, SDL_PATCHLEVEL);
}

static void sdl_audio(void *u, Uint8 *stream, int len) {
    (void)u;
    audio_fill((int16_t *)stream, len / 4);
}
int plat_audio_start(plat_audio_fill fill) {
    SDL_AudioSpec want, got;
    memset(&want, 0, sizeof want);
    want.freq = 48000; want.format = AUDIO_S16SYS; want.channels = 2; want.samples = 1024;
    want.callback = sdl_audio;
    audio_fill = fill;
    audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &got, 0);
    if (!audio_dev) return -1;
    SDL_PauseAudioDevice(audio_dev, 0);
    return 0;
}
void plat_audio_stop(void) { if (audio_dev) SDL_CloseAudioDevice(audio_dev); audio_dev = 0; }

void plat_late_init(void) {}
