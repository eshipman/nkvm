/* net.c - TCP over IPv4/IPv6, by host name or address. */
#include <netdb.h>
#include <unistd.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include "nkvm.h"

/* Return a connected socket, or a listening one if server; -1 on error. */
int net_open(const char *host, const char *port, int server)
{
	struct addrinfo hint = { .ai_flags = AI_PASSIVE, .ai_socktype = SOCK_STREAM }, *res, *a;
	int fd = -1, one = 1, err = getaddrinfo(host, port, &hint, &res);

	if (err)
		return fprintf(stderr, "nkvm: %s: %s\n", host ? host : "*", gai_strerror(err)), -1;
	for (a = res; a; a = a->ai_next, close(fd), fd = -1) {
		if ((fd = socket(a->ai_family, a->ai_socktype, a->ai_protocol)) < 0)
			continue;
		setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
		setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
		if (server ? !bind(fd, a->ai_addr, a->ai_addrlen) && !listen(fd, 4)
			   : !connect(fd, a->ai_addr, a->ai_addrlen))
			break;
	}
	freeaddrinfo(res);
	return fd;
}
