#ifndef XSDK_LOG_ROUND_H
#define XSDK_LOG_ROUND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Where the log's bytes go in a file that never grows past LOG_FILE_BYTES. They go one after another until the file is
// full, then round, over the oldest after the first LOG_FIRST_BYTES. A mark after the newest line says where the oldest
// kept follows; it goes out with each write, and the next write covers it, so a line is one write still.
enum {
	LOG_LINE_BYTES = 512,
	LOG_FILE_BYTES = 1024 * 1024,
	// Kept from the start of the run, however long it gets.
	LOG_FIRST_BYTES = 256 * 1024,
	// The mark's room after a line.
	LOG_MARK_BYTES = 96,
	// The most the file's end is filled with as the log goes round: less than a line and its mark.
	LOG_PAD_BYTES = LOG_LINE_BYTES + LOG_MARK_BYTES,
};
// Programs on the PC find their way round the file by these two lines.
#define LOG_MARK_TEXT "==== log: the newest line is above, the oldest kept below ===="
#define LOG_ROUND_TEXT "==== log: full at 1 MB, so it goes on further up, over the oldest lines ===="

typedef struct {
	// Where the next write goes.
	uint32_t offset_bytes;
	// Where the part that goes round starts, at the start of a write; 0 until the log is past LOG_FIRST_BYTES.
	uint32_t round_bytes;
	bool round;
} LogRound;

// Whether length_bytes, at most LOG_LINE_BYTES, don't fit before the file's end, so xsdk_log_round_start comes first.
bool xsdk_log_round_full(const LogRound *log, size_t length_bytes);
// Fills pad, of LOG_PAD_BYTES, with what goes from offset_bytes to the file's end and returns its length; the next write
// then goes round.
size_t xsdk_log_round_start(LogRound *log, char *pad);
// Moves offset_bytes past the line and returns the bytes to write where it was: the line, and the mark, added after it,
// once the log has gone round. line has LOG_MARK_BYTES of room after length_bytes.
size_t xsdk_log_round_add(LogRound *log, char *line, size_t length_bytes);

#endif
