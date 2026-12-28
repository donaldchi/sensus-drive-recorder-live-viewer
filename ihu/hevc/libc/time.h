/* time.h for FFmpeg's HEVC decoder on the unit: not used by it */
#pragma once
#include <stddef.h>
typedef long long time_t;
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
