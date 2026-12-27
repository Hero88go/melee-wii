/* Late HTTP failures must not revive a cancelled search or report an outage. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
void *memalign(size_t alignment, size_t size); /* Unused platform path. */
#endif
/* Keep this focused test independent of the host libc's strlcpy support. */
#define strlcpy test_strlcpy
static size_t test_strlcpy(char *dst, const char *src, size_t size)
{
    size_t n = strlen(src);
    if (size) {
        size_t copied = n < size - 1 ? n : size - 1;
        memcpy(dst, src, copied);
        dst[copied] = 0;
    }
    return n;
}
#include "../../src/slippi/so_ygws.c"

static int logs, uploads;
void so_mutex_lock(SoMutex *m) { (void)m; }
void so_mutex_unlock(SoMutex *m) { (void)m; }
void so_event_signal(SoEvent *e) { (void)e; }
void so_thread_below_game(int on) { (void)on; }
int so_client_in_match(void) { return 0; }
void so_log(const char *fmt, ...) { (void)fmt; logs++; }
void so_logsend_trigger(const char *reason) { (void)reason; uploads++; }

int main(void)
{
    s_started = 1;
    s_session = 42;
    s_cancelled = 0;
    s_state = SO_YGWS_CONNECTING;
    so_ygws_cancel(); /* Slippi won Both Unranked while OAuth was pending. */
    fail(42, "Could not reach YouGame");
    assert(so_ygws_state() == SO_YGWS_IDLE);
    assert(!s_error[0] && logs == 0 && uploads == 0);
    set_state(42, SO_YGWS_SIGNIN);
    assert(so_ygws_state() == SO_YGWS_IDLE);

    s_session = 43; /* A replacement search must retain its state and error. */
    s_state = SO_YGWS_CONNECTING;
    strlcpy(s_error, "replacement", sizeof(s_error));
    fail(42, "YouGame is busy. Try again soon.");
    set_state(42, SO_YGWS_SIGNIN);
    assert(s_state == SO_YGWS_CONNECTING);
    assert(strcmp(s_error, "replacement") == 0 && logs == 0 && uploads == 0);

    fail(43, "real outage"); /* Genuine active-search failures still report. */
    assert(s_state == SO_YGWS_FAILED);
    assert(strcmp(s_error, "real outage") == 0 && logs == 1 && uploads == 1);
    puts("yg_cancel_test: ok (cancelled, superseded, active failure)");
    return 0;
}
