#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

// Whether a socket's unread data starves the title's other sockets (docs/HARDWARE.md, "XAM's network memory"). XAM
// keeps every TCP segment a title hasn't read yet in one pool per title, sized by XNetStartupParams byte 13 in 4 KB
// units, which only the 76-byte form of the struct carries; the 13-byte form leaves XAM's own. This probe starts the
// network with the pool it is given, has the PC fill some sockets with data it never reads, then moves 4 MB over
// loopback and reports whether it stalls. probe_netpool.txt beside the .xex holds "<PC address> <port> <pool in 4 KB
// units, 0 for the 13-byte struct> <sockets to fill> <their SO_RCVBUF in KB> [<ms the loopback reader stops for after
// each 512 KB>]"; tools/net_source.py serves the port. The devkit's debug XAM stops on an assert given
// the 76-byte struct from a title.

enum {
	NET_INET = 2,
	NET_STREAM = 1,
	NET_TCP = 6,
	NET_SOCKET_LEVEL = 0xFFFF,
	NET_RECEIVE_BUFFER = 0x1002,
	NET_MARK_INSECURE = 0x5801,
	NET_WOULD_BLOCK = 10035,
	NET_IN_PROGRESS = 10036,
	NET_ALREADY = 10037,
	NET_IS_CONNECTED = 10056,
	NET_VERSION = 0x0202,
	STARTUP_SHORT_BYTES = 13,
	STARTUP_LONG_BYTES = 76,
	STARTUP_DATAGRAM_SOCKETS = 2,
	STARTUP_STREAM_SOCKETS = 3,
	STARTUP_RECEIVE_KB = 4,
	STARTUP_POOL = 13,
	OPTION_STARTUP = 1,
	WSADATA_BYTES = 512,
	LOCALHOST = 0x7F000001,
	LOOPBACK_PORT = 7376,
	MAX_FILL = 16,
	CHUNK_BYTES = 16384,
	LOOPBACK_BYTES = 4 * 1024 * 1024,
	FILL_SETTLE_MS = 3000,
	STALL_MS = 5000,
	DRAIN_MS = 3000,
	PAUSE_EVERY_BYTES = 512 * 1024,
	REPORT_MS = 2000,
	SLOW_MS = 200,
	CONNECT_TIMEOUT_MS = 3000,
};

static const uint32_t FIONBIO = 0x8004667E;
static const uint32_t FIONREAD = 0x4004667F;

// sockaddr_in, big-endian as the console is.
typedef struct {
	uint16_t family;
	uint16_t port;
	uint32_t address;
	uint8_t zero[8];
} NetAddress;

static uint8_t chunk[CHUNK_BYTES];
static uint8_t sink[CHUNK_BYTES];

static int64_t now_ms(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static void sleep_ms(unsigned ms)
{
	const struct timespec wait = { ms / 1000, (long)(ms % 1000) * 1000000 };
	nanosleep(&wait, NULL);
}

static int32_t open_socket(void)
{
	const int32_t socket = NetDll_socket(XNCALLER_TITLE, NET_INET, NET_STREAM, NET_TCP);
	if (socket < 0) {
		xsdk_log_write("pool:   socket failed: %d", NetDll_WSAGetLastError());
		return socket;
	}
	const uint32_t on = 1;
	(void)NetDll_setsockopt(XNCALLER_TITLE, socket, NET_SOCKET_LEVEL, NET_MARK_INSECURE, &on, sizeof on);
	return socket;
}

static void set_blocking(int32_t socket, bool blocking)
{
	uint32_t non_blocking = blocking ? 0 : 1;
	(void)NetDll_ioctlsocket(XNCALLER_TITLE, socket, FIONBIO, &non_blocking);
}

static uint32_t waiting_bytes(int32_t socket)
{
	uint32_t bytes = 0;
	(void)NetDll_ioctlsocket(XNCALLER_TITLE, socket, FIONREAD, &bytes);
	return bytes;
}

// Connects without blocking, trying again until connected or CONNECT_TIMEOUT_MS; leaves the socket non-blocking.
static bool connect_to(int32_t socket, uint32_t address, uint16_t port)
{
	const NetAddress to = { NET_INET, port, address, { 0 } };
	set_blocking(socket, false);
	const int64_t start = now_ms();
	while (NetDll_connect(XNCALLER_TITLE, socket, &to, sizeof to) != 0) {
		const int error = NetDll_WSAGetLastError();
		if (error == NET_IS_CONNECTED)
			return true;
		if ((error != NET_WOULD_BLOCK && error != NET_IN_PROGRESS && error != NET_ALREADY) ||
			now_ms() - start > CONNECT_TIMEOUT_MS)
			return false;
		sleep_ms(10);
	}
	return true;
}

static void log_startup_settings(void)
{
	uint8_t settings[STARTUP_LONG_BYTES] = { 0 };
	uint32_t size = sizeof settings;
	const int32_t result = NetDll_XNetGetOpt(XNCALLER_TITLE, OPTION_STARTUP, settings, &size);
	xsdk_log_write("pool: XNetGetOpt(startup): %d, %u bytes: stream sockets %u, receive %u KB, pool %u x 4 KB",
		(int)result, (unsigned)size, settings[STARTUP_STREAM_SOCKETS], settings[STARTUP_RECEIVE_KB],
		settings[STARTUP_POOL]);
}

// Logs a socket call that took SLOW_MS or more, though every socket here is non-blocking.
static void log_slow(const char *what, int64_t started, int result)
{
	const int64_t took = now_ms() - started;
	if (took >= SLOW_MS)
		xsdk_log_write(
			"pool:   %s took %u ms: %d, %d", what, (unsigned)took, result, result < 0 ? NetDll_WSAGetLastError() : 0);
}

// Moves LOOPBACK_BYTES from one socket to another over 127.0.0.1, both non-blocking in one loop, as a relay and its
// reader do; a stall is STALL_MS with nothing moving.
static void run_loopback(unsigned pause_ms)
{
	const int32_t listener = open_socket();
	// XAM asserts on a bind to any address but 0.
	const NetAddress local = { NET_INET, LOOPBACK_PORT, 0, { 0 } };
	if (NetDll_bind(XNCALLER_TITLE, listener, &local, sizeof local) != 0 ||
		NetDll_listen(XNCALLER_TITLE, listener, 1) != 0) {
		xsdk_log_write("pool: loopback listen failed: %d", NetDll_WSAGetLastError());
		return;
	}
	const int32_t sender = open_socket();
	if (!connect_to(sender, LOCALHOST, LOOPBACK_PORT)) {
		xsdk_log_write("pool: loopback connect failed: %d", NetDll_WSAGetLastError());
		return;
	}
	const int32_t receiver = NetDll_accept(XNCALLER_TITLE, listener, NULL, NULL);
	if (receiver < 0) {
		xsdk_log_write("pool: loopback accept failed: %d", NetDll_WSAGetLastError());
		return;
	}
	set_blocking(receiver, false);
	uint32_t sent = 0, received = 0;
	const int64_t start = now_ms();
	int64_t last_progress = start;
	uint32_t next_pause = PAUSE_EVERY_BYTES;
	int64_t next_report = start + REPORT_MS;
	while (received < LOOPBACK_BYTES) {
		if (pause_ms && received >= next_pause) {
			// The reader stops, as a player with full queues does, while the sender keeps sending.
			next_pause += PAUSE_EVERY_BYTES;
			const int64_t until = now_ms() + pause_ms;
			while (now_ms() < until) {
				const int64_t call = now_ms();
				const int n = NetDll_send(XNCALLER_TITLE, sender, chunk, CHUNK_BYTES, 0);
				log_slow("send while paused", call, n);
				if (n > 0 && sent + (uint32_t)n <= LOOPBACK_BYTES)
					sent += (uint32_t)n;
				const int64_t nap = now_ms();
				sleep_ms(5);
				log_slow("a 5 ms sleep while paused", nap, 0);
			}
			xsdk_log_write("pool: loopback reader paused at %u bytes, %u sent, %u waiting", (unsigned)received,
				(unsigned)sent, (unsigned)waiting_bytes(receiver));
			last_progress = now_ms();
		}
		bool moved = false;
		if (sent < LOOPBACK_BYTES) {
			const uint32_t left = LOOPBACK_BYTES - sent;
			const int64_t call = now_ms();
			const int n = NetDll_send(XNCALLER_TITLE, sender, chunk, left < CHUNK_BYTES ? (int)left : CHUNK_BYTES, 0);
			log_slow("send", call, n);
			if (n > 0) {
				sent += (uint32_t)n;
				moved = true;
			} else if (NetDll_WSAGetLastError() != NET_WOULD_BLOCK) {
				xsdk_log_write(
					"pool: loopback send failed after %u bytes: %d", (unsigned)sent, NetDll_WSAGetLastError());
				break;
			}
		}
		const int64_t call = now_ms();
		const int n = NetDll_recv(XNCALLER_TITLE, receiver, sink, sizeof sink, 0);
		log_slow("recv", call, n);
		if (n > 0) {
			received += (uint32_t)n;
			moved = true;
		} else if (n == 0 || NetDll_WSAGetLastError() != NET_WOULD_BLOCK) {
			xsdk_log_write(
				"pool: loopback recv ended after %u bytes: %d", (unsigned)received, NetDll_WSAGetLastError());
			break;
		}
		const int64_t now = now_ms();
		if (now >= next_report) {
			xsdk_log_write("pool: loopback at %u ms: %u sent, %u received", (unsigned)(now - start), (unsigned)sent,
				(unsigned)received);
			next_report = now + REPORT_MS;
		}
		if (moved) {
			last_progress = now;
		} else if (now - last_progress > STALL_MS) {
			xsdk_log_write("pool: loopback STALLED: %u bytes sent, %u received, nothing for %u ms", (unsigned)sent,
				(unsigned)received, (unsigned)STALL_MS);
			break;
		} else {
			const int64_t call = now_ms();
			sleep_ms(1);
			log_slow("a 1 ms sleep", call, 0);
		}
	}
	if (received >= LOOPBACK_BYTES)
		xsdk_log_write("pool: loopback moved %u bytes in %u ms", (unsigned)received, (unsigned)(now_ms() - start));
	(void)NetDll_closesocket(XNCALLER_TITLE, receiver);
	(void)NetDll_closesocket(XNCALLER_TITLE, sender);
	(void)NetDll_closesocket(XNCALLER_TITLE, listener);
}

int main(void)
{
	char pc_text[16];
	unsigned port, pool, fill, fill_kb, pause_ms = 0;
	FILE *const config = fopen("probe_netpool.txt", "r");
	if (!config || fscanf(config, "%15s %u %u %u %u", pc_text, &port, &pool, &fill, &fill_kb) != 5 || pool > 255 ||
		fill > MAX_FILL) {
		xsdk_log_write("pool: probe_netpool.txt must hold \"<PC> <port> <pool> <sockets> <SO_RCVBUF KB>\"");
		return 1;
	}
	if (fscanf(config, "%u", &pause_ms) != 1)
		pause_ms = 0;
	fclose(config);
	unsigned a, b, c, d;
	if (sscanf(pc_text, "%u.%u.%u.%u", &a, &b, &c, &d) != 4) {
		xsdk_log_write("pool: '%s' isn't an IPv4 address", pc_text);
		return 1;
	}
	const uint32_t pc = a << 24 | b << 16 | c << 8 | d;
	memset(chunk, 0x5A, sizeof chunk);

	uint8_t params[STARTUP_LONG_BYTES] = { 0 };
	params[0] = pool ? STARTUP_LONG_BYTES : STARTUP_SHORT_BYTES;
	params[STARTUP_STREAM_SOCKETS] = 32;
	params[STARTUP_DATAGRAM_SOCKETS] = 8;
	params[STARTUP_RECEIVE_KB] = 63;
	params[STARTUP_POOL] = (uint8_t)pool;
	xsdk_log_write("pool: XNetStartup, %u-byte struct, pool %u: %d", params[0], pool,
		(int)NetDll_XNetStartup(XNCALLER_TITLE, params));
	static uint8_t wsa_data[WSADATA_BYTES];
	xsdk_log_write("pool: WSAStartup: %d", (int)NetDll_WSAStartup(XNCALLER_TITLE, NET_VERSION, wsa_data));
	log_startup_settings();

	int32_t filled[MAX_FILL];
	for (unsigned i = 0; i < fill; i++) {
		filled[i] = open_socket();
		const int32_t size = (int32_t)fill_kb * 1024;
		(void)NetDll_setsockopt(XNCALLER_TITLE, filled[i], NET_SOCKET_LEVEL, NET_RECEIVE_BUFFER, &size, sizeof size);
		if (!connect_to(filled[i], pc, (uint16_t)port))
			xsdk_log_write("pool: fill socket %u didn't connect: %d", i, NetDll_WSAGetLastError());
	}
	sleep_ms(FILL_SETTLE_MS);
	uint32_t held = 0;
	for (unsigned i = 0; i < fill; i++)
		held += waiting_bytes(filled[i]);
	xsdk_log_write("pool: %u sockets of %u KB filled, %u bytes unread", fill, fill_kb, (unsigned)held);

	run_loopback(pause_ms);

	// The filled sockets still take what the PC sends once read, so their data was only waiting.
	uint32_t drained = 0;
	const int64_t start = now_ms();
	while (fill && now_ms() - start < DRAIN_MS) {
		for (unsigned i = 0; i < fill; i++) {
			const int n = NetDll_recv(XNCALLER_TITLE, filled[i], sink, sizeof sink, 0);
			if (n > 0)
				drained += (uint32_t)n;
		}
		sleep_ms(1);
	}
	if (fill)
		xsdk_log_write("pool: the filled sockets then read %u bytes in %u ms", (unsigned)drained, (unsigned)DRAIN_MS);
	for (unsigned i = 0; i < fill; i++)
		(void)NetDll_closesocket(XNCALLER_TITLE, filled[i]);
	xsdk_log_write("pool probe: done");
	return 0;
}
