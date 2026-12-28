/* errno.h for FFmpeg's HEVC decoder on the unit: only the numbers, for AVERROR */
#pragma once
#define EPERM 1
#define EDOM 33                                         /* FFmpeg: errors are negative because this is positive */
#define ENOENT 2
#define EIO 5
#define E2BIG 7
#define EAGAIN 11
#define ENOMEM 12
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define EINVAL 22
#define ENOSPC 28
#define ERANGE 34
#define ENOSYS 38
#define ENOTSUP 129
#define EILSEQ 42
#define ETIMEDOUT 138
extern int errno;
