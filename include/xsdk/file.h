#ifndef XSDK_FILE_H
#define XSDK_FILE_H

#include <dirent.h>
#include <stddef.h>
#include <sys/stat.h>

#ifdef __cplusplus
extern "C" {
#endif

// What POSIX's file calls leave out of what the console's kernel gives.

// What stat gives for the entry readdir last returned, from the folder's own listing, so without asking the kernel
// again. It is the entry as it was when it was listed, but for st_atime: FATX's listings give the time it was written
// there (docs/HARDWARE.md, "Drive roots and listings"). -1 with errno EINVAL before the first entry.
int xsdk_readdir_stat(DIR *dir, struct stat *info);

// The name of the file system path is on, as its driver gives it, such as "FATX". Returns 0, or -1 with errno set:
// ERANGE where name_bytes doesn't hold it and its NUL.
int xsdk_file_system_name(const char *path, char *name, size_t name_bytes);

#ifdef __cplusplus
}
#endif

#endif
