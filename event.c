/* event.c - key tracking and the nkvm stream format.
 *
 * Stream = "NKV1" then 12-byte records of three big-endian 32-bit words:
 *   delay_ms | type<<16 | code | value
 * Files and network connections use the same format.
 */
#include <string.h>
#include <time.h>
#include <arpa/inet.h>
#include "nkvm.h"

static const char MAGIC[4] = "NKV1";

int emit(keys_t *k, sink_t *s, const ev_t *e)
{
	if (e->type == EV_KEY && e->code < KEY_CNT) {
		uint8_t bit = 1 << (e->code & 7), *b = &k->down[e->code >> 3];
		*b = e->value ? *b | bit : *b & ~bit;
	}
	return s->put(s, e);
}

int release_all(keys_t *k, sink_t *s)
{
	int rc = 0;
	for (int c = 0; c < KEY_CNT; c++)
		if (k->down[c >> 3] >> (c & 7) & 1)
			rc |= emit(k, s, &(ev_t){ 0, EV_KEY, c, 0 });
	return rc | s->put(s, &(ev_t){ 0, EV_SYN, SYN_REPORT, 0 });
}

static int stream_put(sink_t *s, const ev_t *e)
{
	uint32_t w[3] = { htonl(e->ms), htonl((uint32_t)e->type << 16 | e->code),
			  htonl((uint32_t)e->value) };
	return fwrite(w, sizeof w, 1, s->p) != 1 || (e->type == EV_SYN && fflush(s->p));
}

sink_t stream_sink(FILE *f)
{
	if (!f || fwrite(MAGIC, 4, 1, f) != 1 || fflush(f))
		die("stream");
	return (sink_t){ stream_put, f, -1 };
}

static int tee_put(sink_t *s, const ev_t *e)
{
	sink_t *t = s->p;
	return t[0].put(&t[0], e) | t[1].put(&t[1], e);
}

sink_t tee_sink(sink_t pair[2])
{
	return (sink_t){ tee_put, pair, -1 };
}

static struct timespec add_ms(struct timespec t, uint32_t ms)
{
	long long ns = t.tv_nsec + ms % 1000 * 1000000LL;
	return (struct timespec){ t.tv_sec + ms / 1000 + ns / 1000000000, ns % 1000000000 };
}

/* Pump a stream into out. Each event is due at start + sum of delays, so a
 * file replays with its original timing while a live stream (which arrives
 * no earlier than that) never waits. Held keys are always released at the
 * end, so a dropped stream never leaves keys stuck. */
int stream_run(FILE *f, sink_t *out)
{
	char m[4];
	uint32_t w[3];
	keys_t k = { 0 };
	struct timespec due;
	int rc = 0;

	if (!f || fread(m, 4, 1, f) != 1 || memcmp(m, MAGIC, 4))
		return fputs("nkvm: not an nkvm stream\n", stderr), -1;
	clock_gettime(CLOCK_MONOTONIC, &due);
	while (!rc && fread(w, sizeof w, 1, f) == 1) {
		ev_t e = { ntohl(w[0]), ntohl(w[1]) >> 16, ntohl(w[1]) & 0xffff,
			   (int32_t)ntohl(w[2]) };
		due = add_ms(due, e.ms);
		clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, 0);
		rc = emit(&k, out, &e);
	}
	return release_all(&k, out) | rc;
}
