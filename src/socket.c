#include "socket_private.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>

#include "file_private.h"
#include "net_trace.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/net.h"
#include "xsdk/thread.h"

// POSIX sockets on XAM's (xenia:src/xenia/kernel/xam/xam_net.cc). Each is marked insecure as it's made: on the console
// only such sockets reach the LAN or the internet (docs/HARDWARE.md, "Sockets reach the LAN and the internet when
// marked insecure").

enum {
	SOCKET_SLOTS = XSDK_SOCKET_SLOTS,
	// The most a MSG_PEEK receive reads ahead (PEEKED below).
	PEEK_BYTES = 256,
	CONSOLE_FDS = 3,
	INVALID_SOCKET = -1,
	// Xenia takes it as disabling a socket's encryption (xenia:src/xenia/kernel/xsocket.cc:78-82).
	OPTION_MARK_INSECURE = 0x5801,
	WINSOCK_VERSION = 0x0202,
	// XNetStartupParams: its size, flags, then datagram and stream sockets and receive and send KB, the rest 0
	// (xenia:src/xenia/kernel/xam/xam_net.cc:154-168). The flags changed nothing on the console (docs/HARDWARE.md).
	STARTUP_PARAMS_BYTES = 13,
	STARTUP_DATAGRAM_SOCKETS = 2,
	STARTUP_STREAM_SOCKETS = 3,
	STARTUP_RECEIVE_KB = 4,
	STARTUP_SEND_KB = 5,
	// WSADATA is 400 bytes as Xenia lays it out (xam_net.cc:90-98).
	WSADATA_BYTES = 400,
	MILLISECONDS_PER_SECOND = 1000,
	MICROSECONDS_PER_MILLISECOND = 1000,
	MICROSECONDS_PER_SECOND = 1000000,
};

// Winsock's FIONBIO, which XAM takes (docs/HARDWARE.md).
static const uint32_t FIONBIO = 0x8004667E;

// Winsock's errors, which XAM gives: Xenia's own are them, WSAEFAULT 0x271E and WSAENOTSOCK 0x2736 (xam_net.cc:651,
// 790), and it passes the host's on (xam_net.cc:668-676).
enum {
	WSAEINTR = 10004,
	WSAEBADF = 10009,
	WSAEACCES = 10013,
	WSAEFAULT = 10014,
	WSAEINVAL = 10022,
	WSAEMFILE = 10024,
	WSAEWOULDBLOCK = 10035,
	// ERROR_IO_PENDING: XAM's send, recv, connect and shutdown give it while the stack is busy, as would-block.
	WSA_IO_PENDING = 997,
	WSAEINPROGRESS = 10036,
	WSAEALREADY = 10037,
	WSAENOTSOCK = 10038,
	WSAEDESTADDRREQ = 10039,
	WSAEMSGSIZE = 10040,
	WSAEPROTOTYPE = 10041,
	WSAENOPROTOOPT = 10042,
	WSAEPROTONOSUPPORT = 10043,
	WSAESOCKTNOSUPPORT = 10044,
	WSAEOPNOTSUPP = 10045,
	WSAEPFNOSUPPORT = 10046,
	WSAEAFNOSUPPORT = 10047,
	WSAEADDRINUSE = 10048,
	WSAEADDRNOTAVAIL = 10049,
	WSAENETDOWN = 10050,
	WSAENETUNREACH = 10051,
	WSAENETRESET = 10052,
	WSAECONNABORTED = 10053,
	WSAECONNRESET = 10054,
	WSAENOBUFS = 10055,
	WSAEISCONN = 10056,
	WSAENOTCONN = 10057,
	WSAESHUTDOWN = 10058,
	WSAETIMEDOUT = 10060,
	WSAECONNREFUSED = 10061,
	WSAEHOSTUNREACH = 10065,
	WSANOTINITIALISED = 10093,
};

// A slot's state is its low byte; above it, the calls using its socket now (USERS below).
enum {
	SLOT_FREE,
	SLOT_CLAIMED,
	// The title's socket.
	SLOT_OPEN,
	// Closed by the title while calls were using it: the last of them closes it in XAM.
	SLOT_CLOSING,
	SLOT_STATE_MASK = 0xff,
	SLOT_USER = 0x100,
};

typedef struct {
	// USERS: XAM's closesocket frees the socket at once, and a call another thread is in on it, select's above all,
	// then uses freed memory. .NET closes sockets while its event thread waits on them in select, and on the devkit
	// that stopped the whole console, XBDM too. So each call holds the slot, and close only marks it until the last
	// call lets go.
	uint32_t state;
	int32_t handle;
	bool non_blocking;
	// PEEKED: the console's recv takes no flags (a debug kernel asserts on any), so MSG_PEEK is a receive into this
	// buffer, which the next receives hand out before they take more from the socket. .NET's sockets peek.
	uint16_t peeked_bytes;
	uint8_t peeked[PEEK_BYTES];
} SocketSlot;

// Winsock's linger: two 16-bit fields, on/off first, which XAM keeps (docs/HARDWARE.md, "XAM's sockets and loader,
// milestone 56").
typedef struct {
	uint16_t on;
	uint16_t seconds;
} WinsockLinger;

static SocketSlot sockets[SOCKET_SLOTS];
static pthread_once_t network_once = PTHREAD_ONCE_INIT;
static int network_error;

static void start_network(void)
{
	const XsdkNetworkLimits limits = xsdk_network_limits;
	const uint8_t params[STARTUP_PARAMS_BYTES] = { [0] = STARTUP_PARAMS_BYTES,
		[STARTUP_DATAGRAM_SOCKETS] = limits.datagram_sockets,
		[STARTUP_STREAM_SOCKETS] = limits.stream_sockets,
		[STARTUP_RECEIVE_KB] = limits.receive_kb,
		[STARTUP_SEND_KB] = limits.send_kb };
	const int32_t started = NetDll_XNetStartup(XNCALLER_TITLE, params);
	if (started != 0) {
		xsdk_log_write("socket: XNetStartup failed: %d", (int)started);
		network_error = ENETDOWN;
		return;
	}
	static uint8_t data[WSADATA_BYTES];
	const int32_t error = NetDll_WSAStartup(XNCALLER_TITLE, WINSOCK_VERSION, data);
	if (error != 0) {
		xsdk_log_write("socket: WSAStartup failed: %d", (int)error);
		network_error = ENETDOWN;
	}
}

int xsdk_network_start(void)
{
	(void)pthread_once(&network_once, start_network);
	return network_error;
}

static int errno_from_winsock(int32_t error)
{
	switch (error) {
	case WSAEINTR:
		return EINTR;
	case WSAEBADF:
		return EBADF;
	case WSAEACCES:
		return EACCES;
	case WSAEFAULT:
		return EFAULT;
	case WSAEINVAL:
		return EINVAL;
	case WSAEMFILE:
		return EMFILE;
	case WSAEWOULDBLOCK:
	case WSA_IO_PENDING:
		return EAGAIN;
	case WSAEINPROGRESS:
		return EINPROGRESS;
	case WSAEALREADY:
		return EALREADY;
	case WSAENOTSOCK:
		return ENOTSOCK;
	case WSAEDESTADDRREQ:
		return EDESTADDRREQ;
	case WSAEMSGSIZE:
		return EMSGSIZE;
	case WSAEPROTOTYPE:
	case WSAESOCKTNOSUPPORT:
		return EPROTOTYPE;
	case WSAENOPROTOOPT:
		return ENOPROTOOPT;
	case WSAEPROTONOSUPPORT:
		return EPROTONOSUPPORT;
	case WSAEOPNOTSUPP:
		return EOPNOTSUPP;
	case WSAEPFNOSUPPORT:
		return EPFNOSUPPORT;
	case WSAEAFNOSUPPORT:
		return EAFNOSUPPORT;
	case WSAEADDRINUSE:
		return EADDRINUSE;
	case WSAEADDRNOTAVAIL:
		return EADDRNOTAVAIL;
	case WSAENETDOWN:
	case WSANOTINITIALISED:
		return ENETDOWN;
	case WSAENETUNREACH:
		return ENETUNREACH;
	case WSAENETRESET:
		return ENETRESET;
	case WSAECONNABORTED:
		return ECONNABORTED;
	case WSAECONNRESET:
		return ECONNRESET;
	case WSAENOBUFS:
		return ENOBUFS;
	case WSAEISCONN:
		return EISCONN;
	case WSAENOTCONN:
		return ENOTCONN;
	// Sending after a shutdown is EPIPE in POSIX.
	case WSAESHUTDOWN:
		return EPIPE;
	case WSAETIMEDOUT:
		return ETIMEDOUT;
	case WSAECONNREFUSED:
		return ECONNREFUSED;
	case WSAEHOSTUNREACH:
		return EHOSTUNREACH;
	default:
		return EIO;
	}
}

// Sets errno from XAM's last error; returns -1.
static int fail_from_xam(void)
{
	errno = errno_from_winsock(NetDll_WSAGetLastError());
	return -1;
}

// As fail_from_xam, for a send or a receive, whose SO_SNDTIMEO or SO_RCVTIMEO running out is Winsock's WSAETIMEDOUT
// and POSIX's EAGAIN.
static int fail_transfer(void)
{
	const int32_t error = NetDll_WSAGetLastError();
	errno = error == WSAETIMEDOUT ? EAGAIN : errno_from_winsock(error);
	return -1;
}

// CHECKED: XAM checks its arguments with asserts, which stop a devkit (a debug XAM) where a retail XAM would go on.
// Some sit under the network stack's one spinlock, which XBDM's own sockets take too, so one firing there stops every
// network user, the debugger included. So xsdk turns away what XAM would assert on, with POSIX's errno, before calling
// it (docs/HARDWARE.md, "XAM's network calls assert on their arguments").
static int refuse(int error)
{
	errno = error;
	return -1;
}

// An IPv4 address XAM takes: a whole sockaddr_in, AF_INET.
static int check_address(const struct sockaddr *address, socklen_t length)
{
	if (!address)
		return refuse(EFAULT);
	if (length < sizeof(struct sockaddr_in))
		return refuse(EINVAL);
	if (address->sa_family != AF_INET)
		return refuse(EAFNOSUPPORT);
	return 0;
}

// Copies an address XAM wrote into the caller's, as much as fits, and gives its whole length, as POSIX does.
static void give_address(const struct sockaddr_in *got, struct sockaddr *address, socklen_t *length)
{
	if (address)
		memcpy(address, got, *length < sizeof(*got) ? *length : sizeof(*got));
	*length = sizeof(*got);
}

static SocketSlot *claim_slot(int *fd)
{
	for (int i = 0; i < SOCKET_SLOTS; i++) {
		uint32_t expected = SLOT_FREE;
		if (__atomic_compare_exchange_n(
				&sockets[i].state, &expected, SLOT_CLAIMED, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
			*fd = XSDK_FIRST_SOCKET_FD + i;
			return &sockets[i];
		}
	}
	errno = EMFILE;
	return NULL;
}

static void release_slot(SocketSlot *slot)
{
	__atomic_store_n(&slot->state, SLOT_FREE, __ATOMIC_RELEASE);
}

static void open_slot(SocketSlot *slot, int32_t handle, bool non_blocking)
{
	slot->handle = handle;
	slot->non_blocking = non_blocking;
	slot->peeked_bytes = 0;
	__atomic_store_n(&slot->state, SLOT_OPEN, __ATOMIC_RELEASE);
}

static bool is_open(const SocketSlot *slot)
{
	return (__atomic_load_n(&slot->state, __ATOMIC_ACQUIRE) & SLOT_STATE_MASK) == SLOT_OPEN;
}

static SocketSlot *slot_of(int fd)
{
	if (fd < XSDK_FIRST_SOCKET_FD || fd >= XSDK_FIRST_SOCKET_FD + SOCKET_SLOTS)
		return NULL;
	return &sockets[fd - XSDK_FIRST_SOCKET_FD];
}

// The open socket behind fd, held until let_go (USERS above); NULL if fd isn't one.
static SocketSlot *hold_slot(int fd)
{
	SocketSlot *slot = slot_of(fd);
	if (!slot)
		return NULL;
	uint32_t state = __atomic_load_n(&slot->state, __ATOMIC_ACQUIRE);
	do {
		if ((state & SLOT_STATE_MASK) != SLOT_OPEN)
			return NULL;
	} while (!__atomic_compare_exchange_n(
		&slot->state, &state, state + SLOT_USER, true, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
	return slot;
}

// Closes the slot's socket in XAM once no call holds it, and frees the slot.
static int32_t close_in_xam(SocketSlot *slot)
{
	const int32_t closed = NetDll_closesocket(XNCALLER_TITLE, slot->handle);
	const int32_t error = closed == 0 ? 0 : NetDll_WSAGetLastError();
	release_slot(slot);
	return error;
}

// Lets go of a slot hold_slot gave, closing its socket if the title closed it meanwhile.
static void let_go(SocketSlot *slot)
{
	uint32_t state = __atomic_load_n(&slot->state, __ATOMIC_ACQUIRE);
	uint32_t next;
	do {
		next = state - SLOT_USER;
		// The last user of a socket the title closed: it's this call's to close.
		if (next == SLOT_CLOSING)
			next = SLOT_CLAIMED;
	} while (!__atomic_compare_exchange_n(&slot->state, &state, next, true, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
	if (next == SLOT_CLAIMED) {
		const int saved = errno;
		(void)close_in_xam(slot);
		errno = saved;
	}
}

// The socket behind fd, held until let_go, or NULL with errno ENOTSOCK for another open descriptor and EBADF
// otherwise.
static SocketSlot *find_socket(int fd)
{
	SocketSlot *slot = hold_slot(fd);
	if (!slot)
		errno = (fd >= 0 && fd < CONSOLE_FDS) || xsdk_file_handle(fd) ? ENOTSOCK : EBADF;
	return slot;
}

static void let_go_at_exit(SocketSlot *const *slot)
{
	if (*slot)
		let_go(*slot);
}

// The socket behind fd as name, held until the block ends, or -1 with errno from find_socket.
#define HOLD_SOCKET(name, fd)                                                          \
	SocketSlot *const name __attribute__((cleanup(let_go_at_exit))) = find_socket(fd); \
	if (!name)                                                                         \
	return -1

bool xsdk_socket_fd(int fd)
{
	const SocketSlot *slot = slot_of(fd);
	return slot && is_open(slot);
}

static int32_t clamp_length(size_t length_bytes)
{
	return length_bytes > INT32_MAX ? INT32_MAX : (int32_t)length_bytes;
}

int socket(int domain, int type, int protocol)
{
	const int error = xsdk_network_start();
	if (error) {
		errno = error;
		return -1;
	}
	int fd;
	SocketSlot *slot = claim_slot(&fd);
	if (!slot)
		return -1;
	const int32_t handle = NetDll_socket(XNCALLER_TITLE, domain, type, protocol);
	if (handle == INVALID_SOCKET) {
		release_slot(slot);
		return fail_from_xam();
	}
	const uint32_t on = 1;
	if (NetDll_setsockopt(XNCALLER_TITLE, handle, SOL_SOCKET, OPTION_MARK_INSECURE, &on, sizeof(on)) != 0) {
		const int32_t mark_error = NetDll_WSAGetLastError();
		xsdk_log_write("socket: marking it insecure failed: %d", (int)mark_error);
		(void)NetDll_closesocket(XNCALLER_TITLE, handle);
		release_slot(slot);
		errno = errno_from_winsock(mark_error);
		return -1;
	}
	open_slot(slot, handle, false);
	return fd;
}

// The descriptor is gone at once, as POSIX has it; the socket closes in XAM when no call holds it (USERS above).
int xsdk_socket_close(int fd)
{
	SocketSlot *slot = slot_of(fd);
	if (!slot) {
		errno = (fd >= 0 && fd < CONSOLE_FDS) || xsdk_file_handle(fd) ? ENOTSOCK : EBADF;
		return -1;
	}
	uint32_t state = __atomic_load_n(&slot->state, __ATOMIC_ACQUIRE);
	uint32_t next;
	do {
		if ((state & SLOT_STATE_MASK) != SLOT_OPEN) {
			errno = EBADF;
			return -1;
		}
		next = state == SLOT_OPEN ? SLOT_CLAIMED : (state & ~(uint32_t)SLOT_STATE_MASK) | SLOT_CLOSING;
	} while (!__atomic_compare_exchange_n(&slot->state, &state, next, true, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));
	if (next != SLOT_CLAIMED)
		return 0;
	const int32_t error = close_in_xam(slot);
	if (error) {
		errno = errno_from_winsock(error);
		return -1;
	}
	return 0;
}

int bind(int fd, const struct sockaddr *address, socklen_t length)
{
	HOLD_SOCKET(slot, fd);
	if (check_address(address, length) != 0)
		return -1;
	// The console binds to its own address only: XAM asserts on another (CHECKED).
	if (((const struct sockaddr_in *)address)->sin_addr.s_addr != INADDR_ANY)
		return refuse(EADDRNOTAVAIL);
	return NetDll_bind(XNCALLER_TITLE, slot->handle, address, (int32_t)sizeof(struct sockaddr_in)) == 0
		? 0
		: fail_from_xam();
}

int connect(int fd, const struct sockaddr *address, socklen_t length)
{
	HOLD_SOCKET(slot, fd);
	// AF_UNSPEC's disconnect too: XAM asserts on any family but AF_INET (CHECKED).
	if (check_address(address, length) != 0)
		return -1;
	if (NetDll_connect(XNCALLER_TITLE, slot->handle, address, (int32_t)sizeof(struct sockaddr_in)) == 0)
		return 0;
	const int32_t error = NetDll_WSAGetLastError();
	// Winsock says a non-blocking connect would block, where POSIX says it's in progress.
	errno = error == WSAEWOULDBLOCK || error == WSA_IO_PENDING ? EINPROGRESS : errno_from_winsock(error);
	return -1;
}

int listen(int fd, int backlog)
{
	HOLD_SOCKET(slot, fd);
	return NetDll_listen(XNCALLER_TITLE, slot->handle, backlog) == 0 ? 0 : fail_from_xam();
}

int accept(int fd, struct sockaddr *address, socklen_t *length)
{
	HOLD_SOCKET(slot, fd);
	int accepted_fd;
	SocketSlot *accepted = claim_slot(&accepted_fd);
	if (!accepted)
		return -1;
	// XAM wants somewhere to put the address (xam_net.cc:789-793), where POSIX lets it be left out.
	struct sockaddr_storage from;
	int32_t from_length = sizeof(from);
	const int32_t handle = NetDll_accept(XNCALLER_TITLE, slot->handle, &from, &from_length);
	if (handle == INVALID_SOCKET) {
		release_slot(accepted);
		return fail_from_xam();
	}
	if (address && length) {
		memcpy(address, &from, *length < (socklen_t)from_length ? *length : (socklen_t)from_length);
		*length = (socklen_t)from_length;
	}
	// A Winsock socket takes its listener's blocking mode.
	open_slot(accepted, handle, slot->non_blocking);
	return accepted_fd;
}

ssize_t send(int fd, const void *buffer, size_t length_bytes, int flags)
{
	HOLD_SOCKET(slot, fd);
	(void)flags; // The console's send takes none (PEEKED above).
	if (!buffer && length_bytes)
		return refuse(EFAULT);
	const int32_t sent = NetDll_send(XNCALLER_TITLE, slot->handle, buffer, clamp_length(length_bytes), 0);
	return sent >= 0 ? sent : fail_transfer();
}

// Flags other than MSG_PEEK aren't passed on: the console's recv takes none (PEEKED above).
ssize_t recv(int fd, void *buffer, size_t length_bytes, int flags)
{
	HOLD_SOCKET(slot, fd);
	if (!buffer && length_bytes)
		return refuse(EFAULT);
	if (slot->peeked_bytes) {
		const size_t given = length_bytes < slot->peeked_bytes ? length_bytes : slot->peeked_bytes;
		memcpy(buffer, slot->peeked, given);
		if (!(flags & MSG_PEEK)) {
			slot->peeked_bytes -= (uint16_t)given;
			memmove(slot->peeked, slot->peeked + given, slot->peeked_bytes);
		}
		return (ssize_t)given;
	}
	if (flags & MSG_PEEK) {
		// At least a byte, so that a zero-byte peek waits for data as POSIX's does.
		const size_t wanted = length_bytes == 0 ? 1 : length_bytes < PEEK_BYTES ? length_bytes : PEEK_BYTES;
		const int32_t received = NetDll_recv(XNCALLER_TITLE, slot->handle, slot->peeked, (int32_t)wanted, 0);
		if (received < 0)
			return fail_transfer();
		slot->peeked_bytes = (uint16_t)received;
		const size_t given = length_bytes < (size_t)received ? length_bytes : (size_t)received;
		memcpy(buffer, slot->peeked, given);
		return (ssize_t)given;
	}
	const int32_t received = NetDll_recv(XNCALLER_TITLE, slot->handle, buffer, clamp_length(length_bytes), 0);
	return received >= 0 ? received : fail_transfer();
}

ssize_t sendto(
	int fd, const void *buffer, size_t length_bytes, int flags, const struct sockaddr *to, socklen_t to_length)
{
	HOLD_SOCKET(slot, fd);
	(void)flags; // The console's sendto takes none (PEEKED above).
	if (!buffer && length_bytes)
		return refuse(EFAULT);
	if (to && check_address(to, to_length) != 0)
		return -1;
	const int32_t sent = NetDll_sendto(XNCALLER_TITLE, slot->handle, buffer, clamp_length(length_bytes), 0, to,
		to ? (int32_t)sizeof(struct sockaddr_in) : 0);
	return sent >= 0 ? sent : fail_transfer();
}

ssize_t recvfrom(int fd, void *buffer, size_t length_bytes, int flags, struct sockaddr *from, socklen_t *from_length)
{
	HOLD_SOCKET(slot, fd);
	(void)flags; // The console's recvfrom takes none (PEEKED above).
	if (!buffer && length_bytes)
		return refuse(EFAULT);
	if (from && !from_length)
		return refuse(EFAULT);
	// XAM writes a whole sockaddr_in, and asserts on less room (CHECKED).
	struct sockaddr_in got = { 0 };
	int32_t got_length = sizeof(got);
	const int32_t received = NetDll_recvfrom(
		XNCALLER_TITLE, slot->handle, buffer, clamp_length(length_bytes), 0, (struct sockaddr *)&got, &got_length);
	if (received < 0)
		return fail_transfer();
	if (from_length)
		give_address(&got, from, from_length);
	return received;
}

ssize_t xsdk_socket_read(int fd, void *buffer, size_t length_bytes)
{
	return recv(fd, buffer, length_bytes, 0);
}

ssize_t xsdk_socket_write(int fd, const void *buffer, size_t length_bytes)
{
	return send(fd, buffer, length_bytes, 0);
}

int shutdown(int fd, int how)
{
	HOLD_SOCKET(slot, fd);
	if (how != SHUT_RD && how != SHUT_WR && how != SHUT_RDWR)
		return refuse(EINVAL);
	return NetDll_shutdown(XNCALLER_TITLE, slot->handle, how) == 0 ? 0 : fail_from_xam();
}

static int set_option(const SocketSlot *slot, int level, int name, const void *value, socklen_t length)
{
	return NetDll_setsockopt(XNCALLER_TITLE, slot->handle, level, name, value, (int32_t)length) == 0 ? 0
																									 : fail_from_xam();
}

static int get_option(const SocketSlot *slot, int name, void *value, int32_t length)
{
	int32_t got_length = length;
	return NetDll_getsockopt(XNCALLER_TITLE, slot->handle, SOL_SOCKET, name, value, &got_length) == 0 ? 0
																									  : fail_from_xam();
}

// POSIX's timeval as Winsock's milliseconds, which XAM honours (docs/HARDWARE.md, "XAM's sockets and loader, milestone
// 56").
static int set_timeout(const SocketSlot *slot, int name, const void *value, socklen_t length)
{
	if (length < sizeof(struct timeval)) {
		errno = EINVAL;
		return -1;
	}
	const struct timeval *const timeout = value;
	if (timeout->tv_sec < 0 || timeout->tv_usec < 0 || timeout->tv_usec >= MICROSECONDS_PER_SECOND) {
		errno = EDOM;
		return -1;
	}
	// Rounded up, as 0 waits forever.
	const uint64_t milliseconds = (uint64_t)timeout->tv_sec * MILLISECONDS_PER_SECOND +
		((uint64_t)timeout->tv_usec + MICROSECONDS_PER_MILLISECOND - 1) / MICROSECONDS_PER_MILLISECOND;
	const uint32_t timeout_ms = milliseconds > INT32_MAX ? INT32_MAX : (uint32_t)milliseconds;
	return set_option(slot, SOL_SOCKET, name, &timeout_ms, sizeof(timeout_ms));
}

static int get_timeout(const SocketSlot *slot, int name, void *value, socklen_t *length)
{
	if (*length < sizeof(struct timeval)) {
		errno = EINVAL;
		return -1;
	}
	uint32_t timeout_ms = 0;
	if (get_option(slot, name, &timeout_ms, sizeof(timeout_ms)) != 0)
		return -1;
	*(struct timeval *)value = (struct timeval){ .tv_sec = timeout_ms / MILLISECONDS_PER_SECOND,
		.tv_usec = (suseconds_t)(timeout_ms % MILLISECONDS_PER_SECOND * MICROSECONDS_PER_MILLISECOND) };
	*length = sizeof(struct timeval);
	return 0;
}

static int set_linger(const SocketSlot *slot, const void *value, socklen_t length)
{
	if (length < sizeof(struct linger)) {
		errno = EINVAL;
		return -1;
	}
	const struct linger *const linger = value;
	if (linger->l_linger < 0) {
		errno = EINVAL;
		return -1;
	}
	const WinsockLinger winsock = { .on = linger->l_onoff != 0,
		.seconds = linger->l_linger > UINT16_MAX ? UINT16_MAX : (uint16_t)linger->l_linger };
	return set_option(slot, SOL_SOCKET, SO_LINGER, &winsock, sizeof(winsock));
}

static int get_linger(const SocketSlot *slot, void *value, socklen_t *length)
{
	if (*length < sizeof(struct linger)) {
		errno = EINVAL;
		return -1;
	}
	WinsockLinger winsock = { 0 };
	if (get_option(slot, SO_LINGER, &winsock, sizeof(winsock)) != 0)
		return -1;
	*(struct linger *)value = (struct linger){ .l_onoff = winsock.on, .l_linger = winsock.seconds };
	*length = sizeof(struct linger);
	return 0;
}

int setsockopt(int fd, int level, int name, const void *value, socklen_t length)
{
	HOLD_SOCKET(slot, fd);
	if (!value)
		return refuse(EFAULT);
	if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO))
		return set_timeout(slot, name, value, length);
	if (level == SOL_SOCKET && name == SO_LINGER)
		return set_linger(slot, value, length);
	// XAM reads options of 1 to 3 bytes as one, and asserts on short ones, some under its spinlock (CHECKED): every
	// option it has is an int.
	if (length < sizeof(int32_t))
		return refuse(EINVAL);
	return set_option(slot, level, name, value, length);
}

// XAM refuses SO_ERROR, and none of the options it gives says why a connection failed; its select says only that it
// did, putting the socket in its error set (docs/HARDWARE.md). So SO_ERROR is 0 until then, and EIO, an error of no
// named cause, after.
static int connection_error(const SocketSlot *slot, void *value, socklen_t *length)
{
	if (*length < sizeof(int)) {
		errno = EINVAL;
		return -1;
	}
	WSA_FD_SET failed = { .count = 1, .sockets = { slot->handle } };
	const WSA_TIMEVAL now = { 0 };
	if (NetDll_select(XNCALLER_TITLE, 0, NULL, NULL, &failed, &now) < 0)
		return fail_from_xam();
	*(int *)value = failed.count ? EIO : 0;
	*length = sizeof(int);
	return 0;
}

int getsockopt(int fd, int level, int name, void *value, socklen_t *length)
{
	HOLD_SOCKET(slot, fd);
	if (!value || !length)
		return refuse(EFAULT);
	if (*length < 1)
		return refuse(EINVAL);
	if (level == SOL_SOCKET && name == SO_ERROR)
		return connection_error(slot, value, length);
	if (level == SOL_SOCKET && (name == SO_RCVTIMEO || name == SO_SNDTIMEO))
		return get_timeout(slot, name, value, length);
	if (level == SOL_SOCKET && name == SO_LINGER)
		return get_linger(slot, value, length);
	int32_t got_length = (int32_t)*length;
	if (NetDll_getsockopt(XNCALLER_TITLE, slot->handle, level, name, value, &got_length) != 0)
		return fail_from_xam();
	*length = (socklen_t)got_length;
	return 0;
}

int getsockname(int fd, struct sockaddr *address, socklen_t *length)
{
	HOLD_SOCKET(slot, fd);
	if (!length || (!address && *length))
		return refuse(EFAULT);
	// XAM writes a whole sockaddr_in, and asserts on less room (CHECKED).
	struct sockaddr_in got = { 0 };
	int32_t got_length = sizeof(got);
	if (NetDll_getsockname(XNCALLER_TITLE, slot->handle, (struct sockaddr *)&got, &got_length) != 0)
		return fail_from_xam();
	give_address(&got, address, length);
	return 0;
}

int getpeername(int fd, struct sockaddr *address, socklen_t *length)
{
	HOLD_SOCKET(slot, fd);
	if (!length || (!address && *length))
		return refuse(EFAULT);
	// XAM writes a whole sockaddr_in, and asserts on less room (CHECKED).
	struct sockaddr_in got = { 0 };
	int32_t got_length = sizeof(got);
	if (NetDll_getpeername(XNCALLER_TITLE, slot->handle, (struct sockaddr *)&got, &got_length) != 0)
		return fail_from_xam();
	give_address(&got, address, length);
	return 0;
}

// Sockets only so far; for files it fails with ENOSYS.
int fcntl(int fd, int command, ...)
{
	SocketSlot *const slot __attribute__((cleanup(let_go_at_exit))) = hold_slot(fd);
	if (!slot) {
		errno = (fd >= 0 && fd < CONSOLE_FDS) || xsdk_file_handle(fd) ? ENOSYS : EBADF;
		return -1;
	}
	switch (command) {
	case F_GETFL:
		return O_RDWR | (slot->non_blocking ? O_NONBLOCK : 0);
	case F_SETFL: {
		va_list arguments;
		va_start(arguments, command);
		const int flags = va_arg(arguments, int);
		va_end(arguments);
		uint32_t non_blocking = (flags & O_NONBLOCK) != 0;
		if (NetDll_ioctlsocket(XNCALLER_TITLE, slot->handle, FIONBIO, &non_blocking) != 0)
			return fail_from_xam();
		slot->non_blocking = non_blocking != 0;
		return 0;
	}
	// Titles don't run other programs, so close-on-exec changes nothing.
	case F_GETFD:
	case F_SETFD:
		return 0;
	default:
		errno = EINVAL;
		return -1;
	}
}

static bool add_to_set(WSA_FD_SET *set, int32_t handle)
{
	if (set->count == WSA_FD_SET_SOCKETS)
		return false;
	set->sockets[set->count++] = handle;
	return true;
}

static bool in_set(const WSA_FD_SET *set, int32_t handle)
{
	for (uint32_t i = 0; i < set->count; i++) {
		if (set->sockets[i] == handle)
			return true;
	}
	return false;
}

// Waits without sockets: as long as asked, or never, which can't end.
static int wait_without_sockets(int32_t timeout_ms)
{
	if (timeout_ms < 0) {
		errno = EINVAL;
		return -1;
	}
	(void)xsdk_thread_sleep((uint32_t)timeout_ms);
	return 0;
}

static WSA_TIMEVAL wait_time(int32_t timeout_ms)
{
	return (WSA_TIMEVAL){ .seconds = timeout_ms / MILLISECONDS_PER_SECOND,
		.microseconds = timeout_ms % MILLISECONDS_PER_SECOND * MICROSECONDS_PER_MILLISECOND };
}

// The slots a poll or select holds while XAM waits on their sockets (USERS above), each once, by slot.
typedef struct {
	SocketSlot *slots[SOCKET_SLOTS];
} HeldSlots;

// fd's slot, held by held from now if it wasn't; NULL if fd isn't an open socket.
static SocketSlot *hold_in(HeldSlots *held, int fd)
{
	const SocketSlot *const slot = slot_of(fd);
	if (!slot)
		return NULL;
	SocketSlot **const entry = &held->slots[slot - sockets];
	if (!*entry)
		*entry = hold_slot(fd);
	return *entry;
}

static void let_go_all(HeldSlots *held)
{
	for (int i = 0; i < SOCKET_SLOTS; i++) {
		if (held->slots[i])
			let_go(held->slots[i]);
	}
}

static int poll_held(HeldSlots *held, struct pollfd *fds, nfds_t count, int timeout_ms)
{
	WSA_FD_SET readable = { 0 };
	WSA_FD_SET writable = { 0 };
	WSA_FD_SET failed = { 0 };
	int invalid = 0;
	bool any = false;
	// A descriptor already marked invalid counts as ready, so the wait mustn't block. So is a socket with bytes peeked.
	bool buffered = false;
	for (nfds_t i = 0; i < count; i++) {
		fds[i].revents = 0;
		if (fds[i].fd < 0)
			continue;
		const SocketSlot *slot = hold_in(held, fds[i].fd);
		if (!slot) {
			fds[i].revents = POLLNVAL;
			invalid++;
			continue;
		}
		const bool added = (!(fds[i].events & POLLIN) || add_to_set(&readable, slot->handle)) &&
			(!(fds[i].events & POLLOUT) || add_to_set(&writable, slot->handle)) && add_to_set(&failed, slot->handle);
		if (!added) {
			errno = EINVAL;
			return -1;
		}
		buffered |= slot->peeked_bytes && (fds[i].events & POLLIN);
		any = true;
	}
	if (!any)
		return invalid ? invalid : wait_without_sockets(timeout_ms);
	const WSA_TIMEVAL timeout = wait_time(invalid || buffered ? 0 : timeout_ms);
	if (NetDll_select(XNCALLER_TITLE, 0, &readable, &writable, &failed,
			timeout_ms < 0 && !invalid && !buffered ? NULL : &timeout) < 0)
		return fail_from_xam();
	int ready = invalid;
	for (nfds_t i = 0; i < count; i++) {
		const SocketSlot *slot = fds[i].fd >= 0 && !fds[i].revents ? hold_in(held, fds[i].fd) : NULL;
		if (!slot)
			continue;
		// Winsock's read set is data to read; its except set, a connection that failed, is POLLERR. POLLPRI's urgent
		// data is never reported.
		if (in_set(&readable, slot->handle) || slot->peeked_bytes)
			fds[i].revents |= (short)(fds[i].events & POLLIN);
		if (in_set(&writable, slot->handle))
			fds[i].revents |= POLLOUT;
		if (in_set(&failed, slot->handle))
			fds[i].revents |= POLLERR;
		ready += fds[i].revents != 0;
	}
	return ready;
}

int poll(struct pollfd *fds, nfds_t count, int timeout_ms)
{
	HeldSlots held = { 0 };
	const int ready = poll_held(&held, fds, count, timeout_ms);
	let_go_all(&held);
	return ready;
}

static int select_held(HeldSlots *held, int count, fd_set *read, fd_set *write, fd_set *error, struct timeval *timeout)
{
	fd_set *const sets[] = { read, write, error };
	WSA_FD_SET wanted[3] = { 0 };
	int32_t handles[FD_SETSIZE];
	bool any = false;
	// A socket with bytes peeked is readable now.
	bool buffered = false;
	for (int fd = 0; fd < count && fd < FD_SETSIZE; fd++) {
		for (int s = 0; s < 3; s++) {
			if (!sets[s] || !FD_ISSET(fd, sets[s]))
				continue;
			const SocketSlot *slot = hold_in(held, fd);
			if (!slot) {
				errno = EBADF;
				return -1;
			}
			handles[fd] = slot->handle;
			(void)add_to_set(&wanted[s], slot->handle);
			buffered |= s == 0 && slot->peeked_bytes;
			any = true;
		}
	}
	const int32_t timeout_ms = timeout
		? (int32_t)(timeout->tv_sec * MILLISECONDS_PER_SECOND + timeout->tv_usec / MICROSECONDS_PER_MILLISECOND)
		: -1;
	if (!any)
		return wait_without_sockets(timeout_ms);
	WSA_TIMEVAL wait = wait_time(buffered ? 0 : timeout_ms);
	if (NetDll_select(XNCALLER_TITLE, 0, &wanted[0], &wanted[1], &wanted[2], timeout || buffered ? &wait : NULL) < 0)
		return fail_from_xam();
	int ready = 0;
	for (int fd = 0; fd < count && fd < FD_SETSIZE; fd++) {
		for (int s = 0; s < 3; s++) {
			if (!sets[s] || !FD_ISSET(fd, sets[s]))
				continue;
			const SocketSlot *slot = s == 0 ? hold_in(held, fd) : NULL;
			if (in_set(&wanted[s], handles[fd]) || (slot && slot->peeked_bytes))
				ready++;
			else
				FD_CLR(fd, sets[s]);
		}
	}
	return ready;
}

int select(int count, fd_set *read, fd_set *write, fd_set *error, struct timeval *timeout)
{
	HeldSlots held = { 0 };
	const int ready = select_held(&held, count, read, write, error, timeout);
	let_go_all(&held);
	return ready;
}
