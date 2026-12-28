/* stdio.h for FFmpeg's HEVC decoder on the unit: no files, and nothing is printed */
#pragma once
#include <stddef.h>
#include <stdarg.h>
typedef struct FILE FILE;
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
int snprintf(char *s, size_t n, const char *f, ...);
int vsnprintf(char *s, size_t n, const char *f, va_list ap);
int sscanf(const char *s, const char *f, ...);
