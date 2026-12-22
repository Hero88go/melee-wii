/* slippi_online/so_logsend.h
 * When going online fails (a search's error, YouGame's sign-in, the update
 * check), the last online log lines are sent to the port's log collector
 * over verified HTTPS only. Routine game reports go at most once
 * every two minutes, on a thread of its own. The lines are the ones in
 * logs/log.txt from slippi_online (so_log): no game files, no passwords.
 */
#ifndef SO_LOGSEND_H
#define SO_LOGSEND_H

#include "so_platform.h"

#define SO_LOGSEND_HOST "melee-wii-logs.firescribe-share-worker.workers.dev"

/* Starts a send now (when the network is up and none went out lately).
 * `why` is a short reason, such as the error shown. Never blocks. */
void so_logsend_manual(void);
const char *so_logsend_status(void);
void so_logsend_trigger(const char *why);
/* Sends `text` now, from this thread (the last run's crash report); 0 when the collector has it */
int so_logsend_post_text(const char *why, const char *text, int len);

/* so_platform_ogc.c: the last log lines (up to `size` - 1 bytes, oldest
 * first, NUL-terminated); returns their length */
int so_log_tail(char *out, int size);

#endif
