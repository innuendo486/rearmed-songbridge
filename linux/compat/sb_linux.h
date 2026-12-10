// What the mod's sources take from macOS's C library, for Linux: included before each of them by build.sh (-include).
// The header beside it stands in for Apple's by its own name (CommonCrypto), with linux/compat.c behind it.
#ifndef SB_LINUX_H
#define SB_LINUX_H

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stddef.h>
#include <sys/stat.h>

// struct stat's times, as macOS names them
#define st_mtimespec st_mtim
#define st_atimespec st_atim
#define st_ctimespec st_ctim

// The C library's stable sort on macOS (and the BSDs): a merge sort, 0, or -1 with errno set when there is no memory
// for it (linux/compat.c)
int mergesort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));

#endif
