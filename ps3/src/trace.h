/* What the title was doing, on the disk before it goes on: a console that has to be switched off keeps it. */
#ifndef NUWORLD_PS3_TRACE_H
#define NUWORLD_PS3_TRACE_H

#include <stdbool.h>
#include <stddef.h>

/* crashwoc-log.txt, with the log's lines too: on a USB drive when one is in, else in USRDIR. The starts before it are
 * crashwoc-log-1.txt and up. */
void nw_trace_open(void);
const char *nw_trace_path(void);
/* The start's next step. */
void nw_trace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* The log's lines, as they are. */
void nw_trace_text(const char *text, size_t size);
/* The main thread goes on: when it does not for five seconds, the file gets where it is. */
void nw_trace_beat(void);
/* The title ends as it should. */
void nw_trace_close(void);
/* The last start's last step, when it did not end as it should; or NULL. */
const char *nw_trace_last(void);

#endif
