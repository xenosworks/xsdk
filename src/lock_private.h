#ifndef XSDK_LOCK_PRIVATE_H
#define XSDK_LOCK_PRIVATE_H

#include <stdint.h>

#include "xsdk/kernel.h"

// Must run before anything in newlib does.
void xsdk_lock_init(void);

enum {
	// Tries before the wait. A .NET title start with two threads in the runtime, on the devkit: 3.28 s with none,
	// 2.94 s with 100, 400 or 1500, 3.02 s with 6000.
	XSDK_LOCK_SPINS = 100,
};

// Takes a lock another thread may hold: most holders are out again within microseconds (an allocation, a table
// lookup), and the console has cores to spare, so a few tries first save the wait in the kernel and its two thread
// switches. Free, the lock is taken by the first try.
static inline void xsdk_lock_enter(RTL_CRITICAL_SECTION *section)
{
	for (uint32_t spin = 0; spin < XSDK_LOCK_SPINS; spin++) {
		if (RtlTryEnterCriticalSection(section))
			return;
	}
	RtlEnterCriticalSection(section);
}

#endif
