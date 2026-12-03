/* Log asíncrono: log_printf copia la línea a un búfer circular y vuelve; un hilo
 * aparte la escribe en disco. En la Vita un fflush a la SD desde el hilo principal
 * cuesta 6-10 ms, más de medio fotograma. */
#ifndef NT_LOG_H
#define NT_LOG_H
int log_open(const char *path);
void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
unsigned log_dropped(void);   /* líneas perdidas por búfer lleno */
void log_set_async(void);    /* hasta llamarla, cada línea se escribe y vacía al momento (arranque) */
void log_close(void);         /* vacía y cierra */
#endif
