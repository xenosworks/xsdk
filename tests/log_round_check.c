// Run on the PC (make log_round_check): what a long log leaves in its file, written as src/log.c writes it.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/log_round.h"

enum { LINES = 60000 };

static char file[LOG_FILE_BYTES];
static size_t file_bytes;
static unsigned failed_count;

static void check(const char *name, bool passed)
{
	printf("%s %s\n", passed ? "PASS" : "FAIL", name);
	failed_count += !passed;
}

static bool write_at(const char *bytes, size_t length_bytes, size_t offset)
{
	if (offset > file_bytes || offset + length_bytes > sizeof file)
		return false;
	memcpy(file + offset, bytes, length_bytes);
	if (offset + length_bytes > file_bytes)
		file_bytes = offset + length_bytes;
	return true;
}

int main(void)
{
	LogRound log = { 0 };
	char line[LOG_LINE_BYTES + LOG_MARK_BYTES];
	char pad[LOG_PAD_BYTES];
	bool inside = true, one_mark = true, newest_last = true;
	unsigned rounds = 0;
	srand(1);
	for (unsigned i = 0; i < LINES; i++) {
		// Lines of every length the log writes, up to LOG_LINE_BYTES - 1.
		size_t length = (size_t)snprintf(line, LOG_LINE_BYTES, "line %u ", i);
		const size_t wanted = i % 7 == 0 ? LOG_LINE_BYTES - 1 : length + 1 + (size_t)rand() % 90;
		while (length < wanted - 1)
			line[length++] = '.';
		line[length++] = '\n';
		if (xsdk_log_round_full(&log, length)) {
			const size_t end = log.offset_bytes;
			inside &= write_at(pad, xsdk_log_round_start(&log, pad), end) && file_bytes == sizeof file;
			rounds++;
		}
		const size_t offset = log.offset_bytes;
		inside &= write_at(line, xsdk_log_round_add(&log, line, length), offset);
		if (rounds && i % 97 == 0) {
			const char *const mark = memmem(file, file_bytes, LOG_MARK_TEXT, strlen(LOG_MARK_TEXT));
			one_mark &= mark && !memmem(mark + 1, (size_t)(file + file_bytes - mark) - 1, LOG_MARK_TEXT,
				strlen(LOG_MARK_TEXT));
			newest_last &= mark && mark - 1 - length >= file && memcmp(mark - 1 - length, line, length) == 0;
		}
	}
	check("log: every write stays inside 1 MB, with no gap before it", inside);
	check("log: it went round more than twice", rounds > 2);
	check("log: one mark in the file, whenever it's read", one_mark);
	check("log: the newest line is just above the mark", newest_last);
	check("log: the run's first 256 KB stay", memcmp(file, "line 0 ", 7) == 0 && log.round_bytes >= LOG_FIRST_BYTES &&
		log.round_bytes < LOG_FIRST_BYTES + LOG_LINE_BYTES && !memmem(file, LOG_FIRST_BYTES, "====", 4));
	// The lines from the mark to the file's end, then round to the mark, count up to the newest with none missing.
	const char *at = memmem(file, file_bytes, LOG_MARK_TEXT, strlen(LOG_MARK_TEXT));
	unsigned expected = 0, kept = 0;
	bool in_order = at != NULL;
	for (int part = 0; part < 2 && in_order; part++) {
		const char *c = part ? file + log.round_bytes : at + strlen(LOG_MARK_TEXT) + 1;
		const char *const end = part ? at - 1 : file + file_bytes;
		while (c < end && in_order) {
			const char *const newline = memchr(c, '\n', (size_t)(end - c));
			unsigned number;
			if (memcmp(c, "line ", 5) == 0 && sscanf(c, "line %u ", &number) == 1) {
				in_order = !kept || number == expected;
				expected = number + 1;
				kept++;
			}
			c = newline ? newline + 1 : end;
		}
	}
	check("log: the lines kept are in order and none is missing", in_order && expected == LINES && kept > 1000);
	return failed_count ? 1 : 0;
}
