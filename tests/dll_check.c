#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"

// Loads the DLLs beside it one after another, each built by elf2xex --title-dll at the same base, and checks what a
// title gets (milestone 74). dll_target.xex, from tests/dll_target.c: its exports by ordinal and by name, its data, its
// own kernel import, and the calls to its DllMain as it loads, as a thread starts and ends, and as the last reference
// to it goes. dll_target_ordinals.xex, the same ELF with no names: the same, its ordinals found in the export table.
// dll_plain.xex, from tests/dll_plain.c: a DLL that imports nothing.

enum {
	DLL_PROCESS_DETACH = 0,
	DLL_PROCESS_ATTACH = 1,
	DLL_THREAD_ATTACH = 2,
	DLL_THREAD_DETACH = 3,
	ORDINAL_ADD = 1,
	ORDINAL_CALLS = 2,
	ORDINAL_NAME = 3,
	ORDINAL_COUNT = 4,
	ORDINAL_FREQUENCY = 5,
	ORDINAL_WATCH = 6,
	EXPORTS = 6,
	PLAIN_ORDINAL_DOUBLE = 1,
	PLAIN_ORDINAL_NEXT = 2,
	PLAIN_EXPORTS = 2,
	// Where the Makefile links each of them, its DLL_TARGET_BASE, and more than the pages any of them fills.
	DLL_BASE = 0x8F000000,
	DLL_BYTES = 0x40000,
};

static const char MISSING_PATH[] = "game:\\dll_none.xex";

typedef uint32_t (*AddFunction)(uint32_t a, uint32_t b);
typedef uint32_t (*CallsFunction)(uint32_t reason);
typedef const char *(*NameFunction)(void);
typedef uint32_t (*CountFunction)(void);
typedef uint64_t (*FrequencyFunction)(void);
typedef void (*WatchFunction)(uint32_t *word);
typedef uint32_t (*DoubleFunction)(uint32_t value);
typedef uint32_t (*NextFunction)(void);

static int passed;
static int failed;
// The DLL being checked, which each line names.
static const char *dll;

static void check(const char *name, bool ok)
{
	xsdk_log_write("%s: dll: %s: %s", ok ? "PASS" : "FAIL", dll, name);
	ok ? passed++ : failed++;
}

static void *thread_body(void *argument)
{
	return argument;
}

// Loads the DLL at `path` and looks up its ordinals from 1 to `count`, each of which must lie in the image. Returns its
// handle, or 0 with the DLL unloaded again: left loaded as the title exits, a DLL ended a console run in System Error
// E71 (docs/HARDWARE.md, "A DLL on the console").
static HANDLE load(const char *path, void **exports, uint32_t count)
{
	HANDLE module = 0;
	const NTSTATUS loaded = XexLoadImage(path, XEX_LOAD_IMAGE_TITLE | XEX_LOAD_IMAGE_DLL, 0, &module);
	xsdk_log_write("dll: XexLoadImage(%s): 0x%08X, handle 0x%08X", path, (unsigned)loaded, (unsigned)module);
	check("XexLoadImage loads the DLL beside the title", NT_SUCCESS(loaded) && module);
	if (!NT_SUCCESS(loaded) || !module)
		return 0;

	bool found = true;
	for (uint32_t ordinal = 1; ordinal <= count; ordinal++) {
		const NTSTATUS status = XexGetProcedureAddress(module, ordinal, &exports[ordinal]);
		const uintptr_t address = (uintptr_t)exports[ordinal];
		xsdk_log_write("dll: ordinal %u: 0x%08X at 0x%08X", (unsigned)ordinal, (unsigned)status, (unsigned)address);
		found = found && NT_SUCCESS(status) && address >= DLL_BASE && address < DLL_BASE + DLL_BYTES;
	}
	check("each export's ordinal gives an address in the DLL, at its base", found);
	if (!found) {
		const NTSTATUS unloaded = XexUnloadImage(module);
		xsdk_log_write("dll: unloaded before going on: 0x%08X", (unsigned)unloaded);
		return 0;
	}
	return module;
}

// dll_target.xex, or with `named` false dll_target_ordinals.xex, the same DLL exporting nothing by name.
static void check_target(const char *path, const char *file, bool named)
{
	dll = file;
	void *exports[EXPORTS + 1] = { 0 };
	const HANDLE module = load(path, exports, EXPORTS);
	if (!module)
		return;
	const AddFunction add = (AddFunction)exports[ORDINAL_ADD];
	const CallsFunction calls = (CallsFunction)exports[ORDINAL_CALLS];
	const NameFunction name = (NameFunction)exports[ORDINAL_NAME];
	const CountFunction count = (CountFunction)exports[ORDINAL_COUNT];
	const FrequencyFunction frequency = (FrequencyFunction)exports[ORDINAL_FREQUENCY];
	const WatchFunction watch = (WatchFunction)exports[ORDINAL_WATCH];

	check("an exported function runs: 2 + 3 is 5", add(2, 3) == 5);
	check("the DLL's read-only data is there", strcmp(name(), "dll_target") == 0);
	const uint32_t first = count();
	check("the DLL's data starts as linked and can be written", first == 101 && count() == 102);
	const uint64_t dll_frequency = frequency();
	xsdk_log_write("dll: KeQueryPerformanceFrequency through the DLL: %llu", (unsigned long long)dll_frequency);
	check("the DLL's own kernel import is bound", dll_frequency && dll_frequency == KeQueryPerformanceFrequency());

	// The Makefile exports two of dll_target.xex's by name as well: dll_target_add as "add", dll_target_count under its
	// own name.
	void *by_name_add = (void *)1;
	void *by_name_count = (void *)1;
	void *by_name_none = (void *)1;
	const NTSTATUS add_status = XexGetProcedureAddress(module, (uint32_t)(uintptr_t)"add", &by_name_add);
	const NTSTATUS count_status =
		XexGetProcedureAddress(module, (uint32_t)(uintptr_t)"dll_target_count", &by_name_count);
	const NTSTATUS none_status = XexGetProcedureAddress(module, (uint32_t)(uintptr_t)"dll_target_none", &by_name_none);
	xsdk_log_write("dll: by name: add 0x%08X at 0x%08X, dll_target_count 0x%08X at 0x%08X, dll_target_none 0x%08X",
		(unsigned)add_status, (unsigned)(uintptr_t)by_name_add, (unsigned)count_status,
		(unsigned)(uintptr_t)by_name_count, (unsigned)none_status);
	if (named)
		check("a name gives the address its ordinal does",
			NT_SUCCESS(add_status) && by_name_add == exports[ORDINAL_ADD] && NT_SUCCESS(count_status) &&
				by_name_count == exports[ORDINAL_COUNT]);
	else
		check("a DLL that exports no names gives none",
			!NT_SUCCESS(add_status) && !by_name_add && !NT_SUCCESS(count_status) && !by_name_count);
	check("a name the DLL doesn't export fails", !NT_SUCCESS(none_status) && !by_name_none);
	check("DllMain ran once with DLL_PROCESS_ATTACH as the DLL loaded", calls(DLL_PROCESS_ATTACH) == 1);

	const uint32_t attached = calls(DLL_THREAD_ATTACH);
	const uint32_t detached = calls(DLL_THREAD_DETACH);
	pthread_t thread;
	const bool joined = pthread_create(&thread, NULL, thread_body, NULL) == 0 && pthread_join(thread, NULL) == 0;
	xsdk_log_write("dll: a thread: DLL_THREAD_ATTACH %u to %u, DLL_THREAD_DETACH %u to %u", (unsigned)attached,
		(unsigned)calls(DLL_THREAD_ATTACH), (unsigned)detached, (unsigned)calls(DLL_THREAD_DETACH));
	check("a new thread calls DllMain with DLL_THREAD_ATTACH and DLL_THREAD_DETACH",
		joined && calls(DLL_THREAD_ATTACH) > attached && calls(DLL_THREAD_DETACH) > detached);

	HANDLE by_name = 0;
	const uint32_t handle_status = XexGetModuleHandle(file, &by_name);
	check("XexGetModuleHandle finds the DLL by name", handle_status == 0 && by_name == module);

	HANDLE again = 0;
	const NTSTATUS reloaded = XexLoadImage(path, XEX_LOAD_IMAGE_TITLE | XEX_LOAD_IMAGE_DLL, 0, &again);
	check("loading it again gives the same module without running DllMain again",
		NT_SUCCESS(reloaded) && again == module && calls(DLL_PROCESS_ATTACH) == 1);

	uint32_t process_detaches = 0;
	watch(&process_detaches);
	// A second load that failed took no reference, so the one unload below is then the last.
	const NTSTATUS first_unload = NT_SUCCESS(reloaded) ? XexUnloadImage(module) : 0;
	HANDLE still = 0;
	const bool kept = XexGetModuleHandle(file, &still) == 0 && still == module;
	check("the first of two unloads keeps the DLL loaded", NT_SUCCESS(first_unload) && kept && !process_detaches);
	const NTSTATUS last_unload = XexUnloadImage(module);
	HANDLE gone = 0;
	const bool unloaded = XexGetModuleHandle(file, &gone) != 0;
	xsdk_log_write("dll: unloads 0x%08X and 0x%08X, DLL_PROCESS_DETACH %u", (unsigned)first_unload,
		(unsigned)last_unload, (unsigned)process_detaches);
	check("the last unload calls DllMain with DLL_PROCESS_DETACH and unloads the DLL",
		NT_SUCCESS(last_unload) && process_detaches == 1 && unloaded);
}

// dll_plain.xex: nothing imported, so no import libraries header for the loader to bind.
static void check_plain(const char *path, const char *file)
{
	dll = file;
	void *exports[PLAIN_EXPORTS + 1] = { 0 };
	const HANDLE module = load(path, exports, PLAIN_EXPORTS);
	if (!module)
		return;
	const DoubleFunction twice = (DoubleFunction)exports[PLAIN_ORDINAL_DOUBLE];
	const NextFunction next = (NextFunction)exports[PLAIN_ORDINAL_NEXT];
	check("an exported function runs: twice 21 is 42", twice(21) == 42);
	// DllMain adds 1 to the 7 the data is linked with, and each call adds 1 more.
	const uint32_t first = next();
	check("DllMain ran as it loaded, and its data can be written", first == 9 && next() == 10);
	const NTSTATUS last_unload = XexUnloadImage(module);
	HANDLE gone = 0;
	const bool unloaded = XexGetModuleHandle(file, &gone) != 0;
	xsdk_log_write("dll: unload 0x%08X", (unsigned)last_unload);
	check("its one unload unloads the DLL", NT_SUCCESS(last_unload) && unloaded);
}

int main(void)
{
	check_target("game:\\dll_target.xex", "dll_target.xex", true);
	check_target("game:\\dll_target_ordinals.xex", "dll_target_ordinals.xex", false);
	check_plain("game:\\dll_plain.xex", "dll_plain.xex");

	dll = "dll_none.xex";
	HANDLE missing = 0;
	const NTSTATUS not_there = XexLoadImage(MISSING_PATH, XEX_LOAD_IMAGE_TITLE | XEX_LOAD_IMAGE_DLL, 0, &missing);
	xsdk_log_write("dll: XexLoadImage(%s): 0x%08X", MISSING_PATH, (unsigned)not_there);
	check("loading a DLL that isn't there fails", !NT_SUCCESS(not_there) && !missing);

	xsdk_log_write("dll_check: %d passed, %d failed", passed, failed);
	return failed ? 1 : 0;
}
