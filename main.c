/* nkvm - Networked KVM: command line and wiring of sources to sinks. */
#include <netdb.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "nkvm.h"

static const char USAGE[] =
	"usage: nkvm [options] command [args]\n"
	"  serve [ADDR]      accept clients and inject their input on this machine\n"
	"  send HOST         capture local input and send it to HOST\n"
	"  record FILE       capture local input into FILE\n"
	"  play FILE [HOST]  replay FILE on this machine, or on HOST\n"
	"  list              list the input devices that would be captured\n"
	"options:\n"
	"  -p PORT  TCP port (default 7766)\n"
	"  -k CODE  toggle hotkey, a Linux key code (default 70 = Scroll Lock)\n"
	"  -d DEV   capture only DEV, e.g. /dev/input/event3 (repeatable)\n"
	"  -r FILE  also record forwarded events to FILE\n"
	"  -n       don't grab devices; the local machine still sees input\n"
	"FILE may be - for stdin/stdout.\n";

void die(const char *what)
{
	fputs("nkvm: ", stderr);
	perror(what);
	exit(1);
}

static FILE *open_file(const char *path, const char *mode)
{
	FILE *f = strcmp(path, "-") ? fopen(path, mode) : *mode == 'r' ? stdin : stdout;
	return f ? f : (die(path), NULL);
}

static FILE *dial(const char *host, const char *port)
{
	int fd = net_open(host, port, 0);
	return fd < 0 ? (die(host), NULL) : fdopen(fd, "w");
}

/* Accept clients forever; each gets its own process feeding out. */
static int serve(const char *addr, const char *port, sink_t *out)
{
	struct sockaddr_storage sa;
	socklen_t len = sizeof sa;
	char peer[NI_MAXHOST];
	int lfd = net_open(addr ? addr : "::", port, 1), cfd;

	if (lfd < 0 && !addr)  /* no IPv6 here: fall back to IPv4 only */
		lfd = net_open(0, port, 1);
	if (lfd < 0)
		die("listen");
	signal(SIGCHLD, SIG_IGN);
	fprintf(stderr, "nkvm: listening on port %s\n", port);
	while ((cfd = accept(lfd, (struct sockaddr *)&sa, &len)) >= 0) {
		getnameinfo((struct sockaddr *)&sa, len, peer, sizeof peer, 0, 0, NI_NUMERICHOST);
		fprintf(stderr, "nkvm: client %s\n", peer);
		if (!fork())
			close(lfd), _exit(stream_run(fdopen(cfd, "r"), out) != 0);
		close(cfd), len = sizeof sa;
	}
	die("accept");
	return 1;
}

int main(int argc, char **argv)
{
	static const char *cmds[] = { "serve", "send", "record", "play", "list" };
	char *port = "7766", *rec = 0, *devs[MAXDEV], *a1, *a2;
	int ndev = 0, key = KEY_SCROLLLOCK, grab = 1, cmd = 0, c, fds[MAXDEV];
	sink_t out, pair[2];

	while ((c = getopt(argc, argv, "p:k:d:r:nh")) != -1) {
		if (c == 'p') port = optarg;
		else if (c == 'k') key = atoi(optarg);
		else if (c == 'd' && ndev < MAXDEV) devs[ndev++] = optarg;
		else if (c == 'r') rec = optarg;
		else if (c == 'n') grab = 0;
		else return fputs(USAGE, stderr), c != 'h';
	}
	while (optind < argc && cmd < 5 && strcmp(argv[optind], cmds[cmd]))
		cmd++;
	a1 = optind + 1 < argc ? argv[optind + 1] : 0;
	a2 = optind + 2 < argc ? argv[optind + 2] : 0;
	if (optind >= argc || cmd > 4 || (cmd && cmd < 4 && !a1) || key <= 0 || key >= KEY_CNT)
		return fputs(USAGE, stderr), 1;
	if (cmd == 4)
		return !open_devices(devs, ndev, fds, 1);

	signal(SIGPIPE, SIG_IGN);
	out = cmd == 0 || (cmd == 3 && !a2) ? uinput_sink()
	    : cmd == 2 ? stream_sink(open_file(a1, "wb"))
	    : stream_sink(dial(cmd == 1 ? a1 : a2, port));
	if (rec) {
		pair[0] = out, pair[1] = stream_sink(open_file(rec, "wb"));
		out = tee_sink(pair);
	}
	c = cmd == 0 ? serve(a1, port, &out)
	  : cmd == 3 ? stream_run(open_file(a1, "rb"), &out)
	  : capture_run(devs, ndev, key, grab, &out);
	if (c)
		perror("nkvm");
	return c != 0;
}
