#ifndef XSDK_LOG_H
#define XSDK_LOG_H

#include <stdbool.h>
#include <stddef.h>

#include "xsdk/kernel.h"

#ifdef __cplusplus
extern "C" {
#endif

// Opens <title>.log, the previous run's kept as <title>.log.last. The file stops at 1 MB: past that the newest lines go
// round over the oldest, the first 256 KB left as they are (docs/GUIDE.md, "The log").
NTSTATUS xsdk_log_open(void);
// Where the log is, as a kernel path ("game:\xsdk_test.log", or a device path); NULL before it opens. Others can open
// it for reading while the title writes it.
const char *xsdk_log_path(void);
void xsdk_log_write(const char *format, ...) __attribute__((format(printf, 1, 2)));
// Writes bytes as they are, without adding a newline; stdout and stderr end up here.
void xsdk_log_write_bytes(const char *bytes, size_t length_bytes);
// Whether each line also goes to DbgPrint, for a kernel debugger or Xenia's xenia.log; returns what it was. Off unless
// dbgprint.txt is beside the .xex: on the console DbgPrint costs milliseconds a line (docs/HARDWARE.md, "The log over
// the network, milestone 53").
bool xsdk_log_set_dbgprint(bool on);
// The newest of the log, up to its last 4 KB, whether or not its file opened, for a record of how the title ended
// (xsdk_on_exit, terminate.h). Ends buffer with a zero and returns the bytes before it. From any thread, with no malloc.
size_t xsdk_log_tail(char *buffer, size_t buffer_bytes);
void xsdk_log_close(void);

#ifdef __cplusplus
}
#endif

#endif
