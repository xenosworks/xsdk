#ifndef XSDK_TERMINATE_H
#define XSDK_TERMINATE_H

#ifdef __cplusplus
extern "C" {
#endif

// Has routine run when Xbox Home ends the title, on a thread of the console's with the title frozen; a later call
// replaces it. What the routine gets and may do: docs/GUIDE.md, "A title's life".
void xsdk_on_terminate(void (*routine)(void));

// Has routine run once as the title ends itself, whichever way: main returning, exit, _exit, or a signal, as a failed
// assert or an abort raises; signal is 0 but for the last. It runs on the thread that ends the title, after the atexit
// handlers of an end that runs them, with the log open and the display and the GPU still the title's. After an abort
// that thread may hold newlib's locks, so it may use no stdio or malloc, only the log and raw kernel calls. A later call
// replaces the routine, and NULL takes it out. Xbox Home, and a fault the console stops the title for, don't come here.
void xsdk_on_exit(void (*routine)(int status, int signal));

#ifdef __cplusplus
}
#endif

#endif
