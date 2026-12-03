/* Plataforma PS Vita: vitaGL (pantalla), sceCtrl (input), sceAudioOut en un hilo
 * propio de alta prioridad (el principal nunca espera al audio), archivos en
 * ux0:data/touhou123vita/. */
#include "plat.h"

#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <stdio.h>
#include <string.h>
#include <vitaGL.h>

int _newlib_heap_size_user = 128 * 1024 * 1024;
int plat_screen_w = 960, plat_screen_h = 544;

static int clock_result, grow_result = -1, grow_mib, core4 = -1;
int sceAppMgrGrowMemory(SceSize size, int killMiniApps); /* DMR (artifacts/ref/vita/DMR): sube el presupuesto MAIN hasta 381 MiB */
static int core4_probe(SceSize a, void *b) { (void)a; (void)b; return 0; }
#include "log.h"
/* pasos nuevos de v21 (DMR, 4.º núcleo), después de abrir el log y con una línea antes de cada uno: v21 se caía al
   arrancar sin escribir nada (prueba en hardware del 18/11) */
static int power_cb(int notify_id, int notify_count, int info, void *common) {
    (void)notify_id; (void)notify_count; (void)common;
    /* el tercer argumento son los flags de energía; al registrar el callback llega con todos a 1 (0xffffffff) y se ignora.
       Valores como en PSP (sin comprobar en la Vita): 0x10000 suspendiendo, 0x20000 reanudando, 0x40000 reanudado */
    if (info == -1) return 0;
    log_printf("energía: flags 0x%08x%s%s%s", (unsigned)info, (info & 0x00010000) ? " suspendiendo" : "",
               (info & 0x00020000) ? " reanudando" : "", (info & 0x00040000) ? " reanudado" : "");
    return 0;
}
static int power_thread(SceSize a, void *b) {
    (void)a; (void)b;
    SceUID cb = sceKernelCreateCallback("power", 0, power_cb, NULL);
    scePowerRegisterCallback(cb);
    for (;;) { /* también durante las cargas largas, cuando el bucle principal no corre */
        sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND); sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
        sceKernelDelayThreadCB(1000000);
    }
    return 0;
}
void plat_late_init(void) {
    { SceUID t = sceKernelCreateThread("powercb", power_thread, 0x10000100, 0x1000, 0, 0, NULL); if (t >= 0) sceKernelStartThread(t, 0, NULL); }
    log_printf("arranque: DMR (sceAppMgrGrowMemory)...");
    for (int mib = 125; mib >= 5; mib -= 5) { grow_result = sceAppMgrGrowMemory((SceSize)mib << 20, 1); if (grow_result == 0) { grow_mib = mib; break; } }
    log_printf("DMR: +%d MiB (%08x)%s", grow_mib, (unsigned)grow_result, grow_mib < 125 ? " [RAM-bound] no llegó a 381 MiB" : "");
    log_printf("arranque: prueba del 4.º núcleo...");
    { SceUID t = sceKernelCreateThread("core4", core4_probe, 0x10000100, 0x1000, 0, 0x80000, NULL);
      core4 = t >= 0; if (t >= 0) { sceKernelStartThread(t, 0, NULL); sceKernelWaitThreadEnd(t, NULL, NULL); sceKernelDeleteThread(t); } }
    log_printf("4.º núcleo: %s", core4 ? "disponible (CapUnlocker)" : "no disponible: 3 núcleos");
}
int plat_init(void) {
    /* CPU 500 MHz (objetivo del usuario: exige su plugin de overclock; sin él se queda en 444), bus y GPU 222 */
    clock_result = scePowerSetArmClockFrequency(500);
    if (scePowerGetArmClockFrequency() < 500) clock_result = scePowerSetArmClockFrequency(444);
    scePowerSetBusClockFrequency(222);
    scePowerSetGpuClockFrequency(222);
    scePowerSetGpuXbarClockFrequency(166);
    vglSetDisplayBufferCount(3);
    vglInitWithCustomSizes(0, plat_screen_w, plat_screen_h, 40 << 20, 64 << 20, 16 << 20, 0, SCE_GXM_MULTISAMPLE_NONE); /* RAM para texturas: dos personajes completos no caben solo en CDRAM */
    vglWaitVblankStart(GL_TRUE);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
    sceCtrlSetSamplingModeExt(SCE_CTRL_MODE_DIGITAL);
    return 0;
}

void plat_shutdown(void) { plat_audio_stop(); sceKernelExitProcess(0); }

static uint32_t map_pad(uint32_t p) {
    uint32_t b = 0;
    if (p & SCE_CTRL_UP) b |= BTN_UP;
    if (p & SCE_CTRL_DOWN) b |= BTN_DOWN;
    if (p & SCE_CTRL_LEFT) b |= BTN_LEFT;
    if (p & SCE_CTRL_RIGHT) b |= BTN_RIGHT;
    if (p & SCE_CTRL_SQUARE) b |= BTN_A;
    if (p & SCE_CTRL_CROSS) b |= BTN_B;
    if (p & SCE_CTRL_CIRCLE) b |= BTN_C;
    if (p & SCE_CTRL_TRIANGLE) b |= BTN_D;
    if (p & (SCE_CTRL_LTRIGGER | SCE_CTRL_L1)) b |= BTN_L;
    if (p & (SCE_CTRL_RTRIGGER | SCE_CTRL_R1)) b |= BTN_R;
    if (p & SCE_CTRL_START) b |= BTN_START;
    if (p & SCE_CTRL_SELECT) b |= BTN_SELECT;
    return b;
}

/* P1: la consola (puerto 0) o el primer mando externo (puerto 1, PSTV); P2: el segundo mando externo (puerto 2).
   En una Vita portátil el segundo mando llega con un plugin (p. ej. ds34vita / MiniVitaTV) */
int plat_pump2(uint32_t *b1, uint32_t *b2) {
    /* que la consola no se duerma ni apague la pantalla durante el juego (la app desaparecía sola en la v22) */
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF);
    SceCtrlData pad;
    uint32_t p1 = 0, p2 = 0;
    memset(&pad, 0, sizeof pad);
    int rc0 = sceCtrlPeekBufferPositive(0, &pad, 1);
    if (rc0 >= 0) p1 |= pad.buttons;
    /* registro de entrada cruda (para ver si llega la emulación del agente): cambios y, si no hay, el rc cada segundo */
    { static uint32_t last_raw = 0xffffffffu; static uint64_t last_t; uint64_t now = plat_us();
      if (rc0 >= 0 && pad.buttons != last_raw) { log_printf("botones puerto 0 crudo 0x%08x (rc %d)", (unsigned)pad.buttons, rc0); last_raw = pad.buttons; last_t = now; }
      else if (now - last_t > 1000000u) { log_printf("puerto 0: rc %d, botones 0x%08x sin cambios", rc0, rc0 >= 0 ? (unsigned)pad.buttons : 0u); last_t = now; } }
    memset(&pad, 0, sizeof pad);
    if (sceCtrlPeekBufferPositiveExt2(1, &pad, 1) >= 0) p1 |= pad.buttons;
    memset(&pad, 0, sizeof pad);
    if (sceCtrlPeekBufferPositiveExt2(2, &pad, 1) >= 0) p2 |= pad.buttons;
    uint32_t b = map_pad(p1);
    *b1 = b;
    if (b2) *b2 = map_pad(p2);
    /* START+SELECT durante 2 s: salir (vacía el log) */
    static uint64_t since;
    if ((b & (BTN_START | BTN_SELECT)) == (BTN_START | BTN_SELECT)) {
        if (!since) since = plat_us();
        else if (plat_us() - since > 2000000u) { log_printf("salida: START+SELECT 2 s"); return 0; }
    } else since = 0;
    return 1;
}
int plat_pump(uint32_t *buttons) { return plat_pump2(buttons, NULL); }

void plat_swap(void) { vglSwapBuffers(GL_FALSE); }
uint64_t plat_us(void) { return sceKernelGetProcessTimeWide(); }
void plat_sleep_us(uint32_t us) { sceKernelDelayThread(us); }
const char *plat_data_dir(void) { return "ux0:data/touhou123vita"; }
#include <sys/stat.h>
void plat_mkdir(const char *path) { mkdir(path, 0777); }
const char *plat_log_path(void) { return "ux0:data/touhou123vita/native-log.txt"; }
void plat_info(char *out, int size) {
    SceKernelFreeMemorySizeInfo m;
    memset(&m, 0, sizeof m);
    m.size = sizeof m;
    sceKernelGetFreeMemorySize(&m);
    /* v21 se caía aquí: los argumentos iban en otro orden que el formato y un %s recibía un entero (volcado: strcmp en 0xd8) */
    snprintf(out, (size_t)size,
             "%sVita: CPU %d MHz (pedido 500: %08x), bus %d, GPU %d; DMR +%d MiB (%08x); núcleos %d%s; libre: user %d KiB, cdram %d KiB, phycont %d KiB; vitaGL libre %u KiB",
             grow_mib < 125 ? "[RAM-bound] DMR no dio los 381 MiB (¿plugin no instalado?) " : "",
             scePowerGetArmClockFrequency(), (unsigned)clock_result,
             scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
             grow_mib, (unsigned)grow_result,
             core4 ? 4 : 3, core4 ? " (CapUnlocker activo)" : " (sin CapUnlocker: 3 núcleos)",
             m.size_user / 1024, m.size_cdram / 1024, m.size_phycont / 1024,
             (unsigned)(vglMemFree(VGL_MEM_ALL) / 1024));
}

/* audio: hilo de prioridad 64 (más urgente que el principal, 160 por defecto) que
   mezcla y entrega periodos de 1024 muestras; sceAudioOutOutput bloquea a este
   hilo, nunca al principal */
enum { PERIOD = 1024 };
static plat_audio_fill audio_fill;
static volatile int audio_run;
static SceUID audio_thread_id = -1;
static int audio_port = -1;
static int audio_main(SceSize args, void *argp) {
    (void)args; (void)argp;
    static int16_t buf[2][PERIOD * 2];
    for (int k = 0; audio_run; k ^= 1) {
        audio_fill(buf[k], PERIOD);
        sceAudioOutOutput(audio_port, buf[k]);
    }
    sceAudioOutOutput(audio_port, NULL);
    return 0;
}
int plat_audio_start(plat_audio_fill fill) {
    audio_fill = fill;
    audio_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, PERIOD, 48000, SCE_AUDIO_OUT_MODE_STEREO);
    if (audio_port < 0) return audio_port;
    audio_run = 1;
    audio_thread_id = sceKernelCreateThread("nt_audio", audio_main, 64, 0x10000, 0, 0, NULL);
    if (audio_thread_id < 0) return audio_thread_id;
    return sceKernelStartThread(audio_thread_id, 0, NULL);
}
void plat_audio_stop(void) {
    if (audio_thread_id >= 0) {
        audio_run = 0;
        sceKernelWaitThreadEnd(audio_thread_id, NULL, NULL);
        sceKernelDeleteThread(audio_thread_id);
        audio_thread_id = -1;
    }
    if (audio_port >= 0) sceAudioOutReleasePort(audio_port);
    audio_port = -1;
}

/* Sustituye al __assert_func de newlib: el suyo arrastra fiprintf/_vfiprintf_r, y con ese
   código enlazado vita-elf-create se cuelga al procesar las reubicaciones (12 nov 2026). */
#include "log.h"
void __assert_func(const char *file, int line, const char *func, const char *expr) {
    log_printf("assert: %s:%d %s: %s", file, line, func ? func : "", expr);
    log_close();
    sceKernelExitProcess(1);
    for (;;) {}
}
