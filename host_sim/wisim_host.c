/* wisim_host.c — host-side stub of the wisim API for compile-checking
 * examples on a developer machine.
 *
 * This is NOT a functional multi-node simulator. The examples use
 * file-scope static state, which would be shared across virtual nodes
 * in a single process. A real host simulator would need fork() or
 * subprocesses; that is out of scope for now.
 *
 * What this gives you:
 *   - confidence the example main.c is valid C that uses the wisim API
 *     correctly (compiles cleanly with -Wall -Werror)
 *   - a place to hand-write protocol sims later if desired
 *
 * Run `make check` to compile every example with these stubs.
 */
#include "wisim.h"
#include <stdio.h>
#include <stdarg.h>

#include <stddef.h>

static char            s_self = 'A';
static wisim_recv_cb_t s_user_recv = NULL;

int  wisim_begin(const wisim_config_t *cfg)
{
    if (cfg) s_user_recv = cfg->on_recv;
    return 0;
}
char wisim_self(void) { return s_self; }
int  wisim_broadcast(const uint8_t *d, size_t n) { (void)d; (void)n; return 0; }
int  wisim_unicast(char dest, const uint8_t *d, size_t n) { (void)dest; (void)d; (void)n; return 0; }
int  wisim_schedule(uint32_t delay_ms, wisim_timer_cb_t cb, void *arg)
{ (void)delay_ms; (void)cb; (void)arg; return 0; }
void wisim_log(const char *fmt, ...)
{
    va_list ap; va_start(ap, fmt);
    printf("[host] "); vprintf(fmt, ap); printf("\n");
    va_end(ap);
}

/* Keep referenced so the linker doesn't drop unused stubs. */
void wisim_host_keep_alive(void) { (void)s_user_recv; }
