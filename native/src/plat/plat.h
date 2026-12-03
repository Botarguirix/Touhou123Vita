/* Capa de plataforma del motor nativo: una implementación para la Vita
 * (plat_vita.c: vitaGL, sceCtrl, sceAudioOut) y otra para PC (plat_sdl.c: SDL2). */
#ifndef NT_PLAT_H
#define NT_PLAT_H
#include <stdint.h>

/* botones lógicos (bits) */
enum {
    BTN_UP = 1u << 0, BTN_DOWN = 1u << 1, BTN_LEFT = 1u << 2, BTN_RIGHT = 1u << 3,
    BTN_A = 1u << 4, BTN_B = 1u << 5, BTN_C = 1u << 6, BTN_D = 1u << 7,
    BTN_L = 1u << 8, BTN_R = 1u << 9, BTN_START = 1u << 10, BTN_SELECT = 1u << 11,
};

/* resolución de la pantalla física (960x544 en la Vita) */
extern int plat_screen_w, plat_screen_h;

int plat_init(void);            /* ventana/pantalla y contexto GL; 0 = bien */
void plat_shutdown(void);
int plat_pump(uint32_t *buttons); /* eventos e input; 0 = pedir salir */
int plat_pump2(uint32_t *b1, uint32_t *b2); /* dos jugadores: P1 y P2 (0 en b2 si no hay segundo mando) */
void plat_swap(void);           /* presenta el fotograma (con vsync) */
uint64_t plat_us(void);         /* reloj monotónico en microsegundos */
void plat_sleep_us(uint32_t us);
const char *plat_data_dir(void);  /* carpeta de los DAT */
const char *plat_log_path(void);
void plat_mkdir(const char *path);  /* crea una carpeta si no existe */
void plat_late_init(void);       /* pasos de arranque que se registran (Vita: DMR, 4.º núcleo) */
void plat_info(char *out, int size); /* relojes, memoria: una línea para el log */

/* audio: la plataforma abre la salida y llama a fill desde su propio hilo
   (48 kHz, estéreo, int16 intercalado) */
typedef void (*plat_audio_fill)(int16_t *out, int frames);
int plat_audio_start(plat_audio_fill fill);
void plat_audio_stop(void);
#endif
