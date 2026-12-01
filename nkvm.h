/* nkvm - Networked KVM. Shared types and module interfaces.
 *
 * Data flows from one source to one sink:   source --ev_t--> sink
 *   sources: capture_run (local devices), stream_run (file or socket)
 *   sinks:   uinput_sink (inject here), stream_sink (file or socket), tee_sink
 */
#ifndef NKVM_H
#define NKVM_H
#include <stdint.h>
#include <stdio.h>
#include <linux/input.h>

#define MAXDEV 32

/* One input event; ms is the delay since the previous event. */
typedef struct { uint32_t ms; uint16_t type, code; int32_t value; } ev_t;

/* Anything that consumes events. put() returns 0 on success. */
typedef struct sink sink_t;
struct sink { int (*put)(sink_t *, const ev_t *); void *p; int fd; };

/* Set of keys/buttons currently held down. */
typedef struct { uint8_t down[KEY_CNT / 8]; } keys_t;

/* event.c */
int emit(keys_t *k, sink_t *s, const ev_t *e);   /* put, tracking held keys */
int release_all(keys_t *k, sink_t *s);           /* release every held key */
sink_t stream_sink(FILE *f);
sink_t tee_sink(sink_t pair[2]);
int stream_run(FILE *f, sink_t *out);

/* input.c */
sink_t uinput_sink(void);
int open_devices(char **paths, int n, int *fds, int verbose);
int capture_run(char **paths, int n, int hotkey, int grab, sink_t *out);

/* net.c */
int net_open(const char *host, const char *port, int server);

/* main.c */
void die(const char *what);
#endif
