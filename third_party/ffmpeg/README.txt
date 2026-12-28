FFmpeg 7.1.6: the files its HEVC (H.265) decoder needs and no others, unmodified, in their own folders.

  from     https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz
  SHA-256  d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f

Licence: LGPL 2.1 or later (COPYING.LGPLv2.1). None of these files is one of those that LICENSE.md names as GPL.

There is no configure here: ihu/hevc/config.h (made by tools/make-hevc-config.py) says what is on, ihu/hevc/hevc.c stands in for
the rest of FFmpeg, and ihu/hevc/sources.py lists the files that are compiled. The others here are included by them.
