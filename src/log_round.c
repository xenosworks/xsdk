#include "log_round.h"

#include <string.h>

static const char mark[] = "\n" LOG_MARK_TEXT "\n";
static const char round_line[] = "\n" LOG_ROUND_TEXT "\n";
_Static_assert(sizeof mark <= LOG_MARK_BYTES && sizeof round_line <= LOG_MARK_BYTES, "the marks fit their room");

bool xsdk_log_round_full(const LogRound *log, size_t length_bytes)
{
	return log->offset_bytes + length_bytes + LOG_MARK_BYTES > LOG_FILE_BYTES;
}

size_t xsdk_log_round_start(LogRound *log, char *pad)
{
	// At least LOG_MARK_BYTES, as the last write left room for the mark.
	const size_t bytes = LOG_FILE_BYTES - log->offset_bytes;
	memset(pad, ' ', bytes);
	memcpy(pad, round_line, sizeof round_line - 1);
	pad[bytes - 1] = '\n';
	log->offset_bytes = log->round_bytes;
	log->round = true;
	return bytes;
}

size_t xsdk_log_round_add(LogRound *log, char *line, size_t length_bytes)
{
	if (!log->round_bytes && log->offset_bytes >= LOG_FIRST_BYTES)
		log->round_bytes = log->offset_bytes;
	log->offset_bytes += (uint32_t)length_bytes;
	if (!log->round)
		return length_bytes;
	memcpy(line + length_bytes, mark, sizeof mark - 1);
	return length_bytes + sizeof mark - 1;
}
