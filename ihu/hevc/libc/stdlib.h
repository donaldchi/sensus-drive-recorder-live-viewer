/* stdlib.h for FFmpeg's HEVC decoder on the unit: memory goes through av_malloc (ihu/hevc/hevc.c) */
#pragma once
#include <stddef.h>
void abort(void);
int abs(int v);
long long llabs(long long v);
void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *));
long strtol(const char *s, char **end, int base);
#define EXIT_FAILURE 1
#define EXIT_SUCCESS 0
