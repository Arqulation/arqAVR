/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#define _GNU_SOURCE  // dladdr
#include "uzebox/net.h"

#ifdef _WIN32

const struct EspNet* netGet(void) {
	return NULL;
}
void netPoll(void) { }
void netCloseAll(void) { }
const char* netAsked(void) {
	return NULL;
}

#else

#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

#define KEPT 0x10000u
#define WAIT 8000  // milliseconds for each address to answer

// Looking a name up can't be stopped, so a thread of its own does it, and whichever of the two is last frees this
struct Job {
	atomic_int users;
	atomic_int state;  // an EspLinkState
	int fd;            // once that is ESP_OPEN
	char host[128], port[8];
};

struct Connection {
	struct Job* job;
	uint64_t id;
	int fd;            // -1 once closed
	bool ended;        // the other side closed it
	uint32_t came, went, flushed, seen;
	uint8_t in[KEPT], out[KEPT];
};

static struct Connection* connections[ESP_LINKS];
static char asked[140];
static bool askedNew;

static void leave(struct Job* j) {
	if (atomic_fetch_sub(&j->users, 1) == 1) {
		if (atomic_load(&j->state) == ESP_OPEN && j->fd >= 0) {
			close(j->fd);
		}
		free(j);
	}
}

static int reach(const struct addrinfo* a) {
	int const fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		return -1;
	}
	int const yes = 1;
	setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
#ifdef SO_NOSIGPIPE
	setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif
	int wrong = 0;
	socklen_t size = sizeof(wrong);
	struct pollfd ready = { fd, POLLOUT, 0 };
	if (fcntl(fd, F_SETFL, O_NONBLOCK) || fcntl(fd, F_SETFD, FD_CLOEXEC) ||
		(connect(fd, a->ai_addr, a->ai_addrlen) && (errno != EINPROGRESS || poll(&ready, 1, WAIT) <= 0 ||
		getsockopt(fd, SOL_SOCKET, SO_ERROR, &wrong, &size) || wrong))) {
		close(fd);
		return -1;
	}
	return fd;
}

static void* work(void* data) {
	struct Job* const j = data;
	struct addrinfo const hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM };
	struct addrinfo* found = NULL;
	int state = ESP_NO_NAME;
	if (!getaddrinfo(j->host, j->port, &hints, &found)) {
		state = ESP_FAILED;
		// Alone, nobody waits for it any more
		for (const struct addrinfo* a = found; a && state != ESP_OPEN && atomic_load(&j->users) > 1; a = a->ai_next) {
			j->fd = reach(a);
			state = j->fd >= 0 ? ESP_OPEN : ESP_FAILED;
		}
		freeaddrinfo(found);
	}
	atomic_store(&j->state, state);
	leave(j);
	return NULL;
}

// The core may be unloaded while a thread still waits for a name, so its code stays
static void stay(void) {
	static bool done;
	Dl_info info;
	if (!done && dladdr((void*) &asked, &info) && info.dli_fname) {
		(void) dlopen(info.dli_fname, RTLD_NOW | RTLD_NODELETE);
	}
	done = true;
}

static struct Connection* find(unsigned link, uint64_t id) {
	struct Connection* const c = connections[link];
	return c && c->id == id ? c : NULL;
}

static void hangUp(struct Connection* c) {
	if (c->fd >= 0) {
		close(c->fd);
	}
	c->fd = -1;
	c->ended = true;
}

static void drop(unsigned link) {
	struct Connection* const c = connections[link];
	if (c) {
		hangUp(c);
		if (c->job) {
			leave(c->job);
		}
		free(c);
	}
	connections[link] = NULL;
}

static void netOpen(unsigned link, uint64_t id, const char* host, unsigned port) {
	char at[sizeof(asked)];
	snprintf(at, sizeof(at), "%.127s:%u", host, port);
	if (find(link, id)) {
		return;
	}
	drop(link);
	struct Connection* const c = calloc(1, sizeof(*c));
	struct Job* const j = calloc(1, sizeof(*j));
	pthread_t thread;
	if (!c || !j) {
		free(c);
		free(j);
		return;
	}
	memcpy(asked, at, sizeof(asked));
	askedNew = true;
	c->fd = j->fd = -1;
	c->id = id;
	c->job = j;
	connections[link] = c;
	snprintf(j->host, sizeof(j->host), "%s", host);
	snprintf(j->port, sizeof(j->port), "%u", port);
	atomic_init(&j->users, 2);
	atomic_init(&j->state, ESP_CONNECTING);
	stay();
	if (pthread_create(&thread, NULL, work, j)) {
		atomic_store(&j->state, ESP_FAILED);
		leave(j);
	} else {
		pthread_detach(thread);
	}
}

static enum EspLinkState netState(unsigned link, uint64_t id) {
	struct Connection* const c = find(link, id);
	if (!c) {
		return ESP_FAILED;
	}
	if (!c->job) {
		return ESP_OPEN;
	}
	enum EspLinkState const state = (enum EspLinkState) atomic_load(&c->job->state);
	if (state == ESP_OPEN) {
		c->fd = c->job->fd;
		c->job->fd = -1;
		leave(c->job);
		c->job = NULL;
	}
	return state;
}

static int netReady(unsigned link, uint64_t id, uint32_t at) {
	struct Connection* const c = find(link, id);
	if (!c || at > c->came || c->came - at > KEPT) {
		return -1;
	}
	c->seen = at > c->seen ? at : c->seen;
	return at == c->came && c->ended ? -1 : (int) (c->came - at);
}

static uint8_t netByte(unsigned link, uint64_t id, uint32_t at) {
	struct Connection* const c = find(link, id);
	return c ? c->in[at % KEPT] : 0;
}

static void flush(struct Connection* c) {
	while (c->fd >= 0 && c->flushed != c->went) {
		uint32_t const from = c->flushed % KEPT, left = c->went - c->flushed;
		ssize_t const n = send(c->fd, c->out + from, left < KEPT - from ? left : KEPT - from, MSG_NOSIGNAL);
		if (n <= 0) {
			if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
				return;
			}
			hangUp(c);
			return;
		}
		c->flushed += (uint32_t) n;
	}
}

static bool netSend(unsigned link, uint64_t id, uint32_t at, const uint8_t* bytes, unsigned count) {
	struct Connection* const c = find(link, id);
	if (!c || at > c->went || c->went - at > KEPT) {
		return false;
	}
	for (unsigned i = 0; i < count; i++, at++) {
		if (at != c->went) {
			if (c->out[at % KEPT] != bytes[i]) {
				hangUp(c);
				return false;
			}
		} else if (c->ended || c->went - c->flushed == KEPT) {
			return false;
		} else {
			c->out[c->went++ % KEPT] = bytes[i];
		}
	}
	flush(c);
	return true;
}

static void netClose(unsigned link, uint64_t id) {
	struct Connection* const c = find(link, id);
	int const state = c && c->job ? atomic_load(&c->job->state) : ESP_NONE;
	if (state == ESP_CONNECTING || state == ESP_OPEN) {
		drop(link);
	} else if (c) {
		hangUp(c);  // what it had is kept, for a machine put back to before this
	}
}

const struct EspNet* netGet(void) {
	static const struct EspNet net = { netOpen, netState, netReady, netByte, netSend, netClose };
	return &net;
}

void netPoll(void) {
	for (unsigned i = 0; i < ESP_LINKS; i++) {
		struct Connection* const c = connections[i];
		if (!c || c->fd < 0) {
			continue;
		}
		flush(c);
		// Half of what is kept stays behind the console, for it to be put back to
		while (c->fd >= 0 && c->came - c->seen < KEPT / 2) {
			uint32_t const from = c->came % KEPT, room = KEPT / 2 - (c->came - c->seen);
			ssize_t const n = recv(c->fd, c->in + from, room < KEPT - from ? room : KEPT - from, 0);
			if (n > 0) {
				c->came += (uint32_t) n;
			} else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
				break;
			} else {
				hangUp(c);
			}
		}
	}
}

void netCloseAll(void) {
	for (unsigned i = 0; i < ESP_LINKS; i++) {
		drop(i);
	}
	askedNew = false;
}

const char* netAsked(void) {
	bool const was = askedNew;
	askedNew = false;
	return was ? asked : NULL;
}

#endif
