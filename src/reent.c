#include "reent_private.h"

#include <pthread.h>
#include <reent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "xsdk/log.h"

// newlib (built with __DYNAMIC_REENT__) reaches each thread's errno and stdio state through __getreent.

static pthread_key_t reent_key;
static bool reent_key_ready;

static void free_reent(void *value)
{
	// The main thread's, should it end through pthread_exit, is newlib's static state, which other threads still use.
	if (value == _impure_ptr)
		return;
	_reclaim_reent(value);
	_free_r(_impure_ptr, value);
}

void xsdk_reent_init(void)
{
	if (pthread_key_create(&reent_key, free_reent) != 0) {
		xsdk_log_write("reent: pthread_key_create failed; threads will share errno");
		return;
	}
	// The main thread keeps newlib's static state.
	(void)pthread_setspecific(reent_key, _impure_ptr);
	reent_key_ready = true;
}

static struct _reent *new_reent(void);

// Every errno goes through here. The usual case reads the thread's slot as pthread_getspecific does, inline, so that
// this needs no frame: on Xenon, a return address saved and loaded again a few instructions later stalls on its own
// store (a load-hit-store).
struct _reent *__getreent(void)
{
	if (__builtin_expect(reent_key_ready, 1)) {
		void *const *slots;
		__asm__("lwz %0, 0(13)" : "=r"(slots));
		struct _reent *reent = slots[-(int32_t)reent_key - 1];
		if (__builtin_expect(reent != NULL, 1))
			return reent;
	}
	return new_reent();
}

// The main thread's before the key exists, or a new one for a thread that has none yet.
static __attribute__((noinline)) struct _reent *new_reent(void)
{
	if (!reent_key_ready)
		return _impure_ptr;
	struct _reent *reent;
	// Allocate against the main thread's state; plain malloc would ask for this thread's, and recurse.
	reent = _malloc_r(_impure_ptr, sizeof(*reent));
	if (!reent)
		return _impure_ptr;
	_REENT_INIT_PTR(reent);
	(void)pthread_setspecific(reent_key, reent);
	return reent;
}
