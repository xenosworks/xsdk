#pragma once

// A diagnostic, off unless built with make SDK_CFLAGS=-DXSDK_NET_TRACE=1: every call into XAM's network stack goes
// to DbgPrint before and after, with its thread. On the debug devkit a failed assert under the stack's lock stops the
// whole console, XBDM too, but XBDM's stream reaches the PC up to the stop: the last call started and not finished is
// the one (docs/HARDWARE.md, "Closing a socket another call is using"). Include after xsdk/kernel.h.

#include <pthread.h>
#include <stdint.h>

#include "xsdk/kernel.h"

#ifndef XSDK_NET_TRACE
#define XSDK_NET_TRACE 0
#endif

#if XSDK_NET_TRACE
#define NET_TRACED(name, call, format, ...)                                           \
	({                                                                                \
		const unsigned trace_thread_ = (unsigned)(uintptr_t)pthread_self();           \
		(void)DbgPrint("net %x > " name " " format "\n", trace_thread_, __VA_ARGS__); \
		const int32_t trace_result_ = (int32_t)(call);                                \
		(void)DbgPrint("net %x < " name " %d\n", trace_thread_, (int)trace_result_);  \
		trace_result_;                                                                \
	})
#define NetDll_socket(c, f, t, p) \
	NET_TRACED("socket", NetDll_socket(c, f, t, p), "%d %d %d", (int)(f), (int)(t), (int)(p))
#define NetDll_closesocket(c, s) NET_TRACED("closesocket", NetDll_closesocket(c, s), "%d", (int)(s))
#define NetDll_bind(c, s, a, l) \
	NET_TRACED("bind", NetDll_bind(c, s, a, l), "%d %p %d", (int)(s), (const void *)(a), (int)(l))
#define NetDll_connect(c, s, a, l) \
	NET_TRACED("connect", NetDll_connect(c, s, a, l), "%d %p %d", (int)(s), (const void *)(a), (int)(l))
#define NetDll_listen(c, s, b) NET_TRACED("listen", NetDll_listen(c, s, b), "%d %d", (int)(s), (int)(b))
#define NetDll_accept(c, s, a, l) \
	NET_TRACED("accept", NetDll_accept(c, s, a, l), "%d %p %p", (int)(s), (void *)(a), (void *)(l))
#define NetDll_send(c, s, b, l, f) \
	NET_TRACED("send", NetDll_send(c, s, b, l, f), "%d %p %d %d", (int)(s), (const void *)(b), (int)(l), (int)(f))
#define NetDll_recv(c, s, b, l, f) \
	NET_TRACED("recv", NetDll_recv(c, s, b, l, f), "%d %p %d %d", (int)(s), (void *)(b), (int)(l), (int)(f))
#define NetDll_sendto(c, s, b, l, f, a, n)                                                                     \
	NET_TRACED("sendto", NetDll_sendto(c, s, b, l, f, a, n), "%d %p %d %d %p %d", (int)(s), (const void *)(b), \
		(int)(l), (int)(f), (const void *)(a), (int)(n))
#define NetDll_recvfrom(c, s, b, l, f, a, n)                                                                           \
	NET_TRACED("recvfrom", NetDll_recvfrom(c, s, b, l, f, a, n), "%d %p %d %d %p %p", (int)(s), (void *)(b), (int)(l), \
		(int)(f), (void *)(a), (void *)(n))
#define NetDll_shutdown(c, s, h) NET_TRACED("shutdown", NetDll_shutdown(c, s, h), "%d %d", (int)(s), (int)(h))
#define NetDll_setsockopt(c, s, l, n, v, z)                                                               \
	NET_TRACED("setsockopt", NetDll_setsockopt(c, s, l, n, v, z), "%d %d 0x%x %p %d", (int)(s), (int)(l), \
		(unsigned)(n), (const void *)(v), (int)(z))
#define NetDll_getsockopt(c, s, l, n, v, z)                                                               \
	NET_TRACED("getsockopt", NetDll_getsockopt(c, s, l, n, v, z), "%d %d 0x%x %p %p", (int)(s), (int)(l), \
		(unsigned)(n), (void *)(v), (void *)(z))
#define NetDll_getsockname(c, s, a, l) \
	NET_TRACED("getsockname", NetDll_getsockname(c, s, a, l), "%d %p %p", (int)(s), (void *)(a), (void *)(l))
#define NetDll_getpeername(c, s, a, l) \
	NET_TRACED("getpeername", NetDll_getpeername(c, s, a, l), "%d %p %p", (int)(s), (void *)(a), (void *)(l))
#define NetDll_ioctlsocket(c, s, m, a) \
	NET_TRACED("ioctlsocket", NetDll_ioctlsocket(c, s, m, a), "%d 0x%x %p", (int)(s), (unsigned)(m), (void *)(a))
#define NetDll_select(c, n, r, w, e, t) \
	NET_TRACED(                         \
		"select", NetDll_select(c, n, r, w, e, t), "%p %p %p %p", (void *)(r), (void *)(w), (void *)(e), (void *)(t))
#define NetDll_XNetDnsLookup(c, n, e, r) NET_TRACED("dnslookup", NetDll_XNetDnsLookup(c, n, e, r), "%s", (n))
#define NetDll_XNetDnsRelease(c, r)      NET_TRACED("dnsrelease", NetDll_XNetDnsRelease(c, r), "%p", (void *)(r))
#endif
