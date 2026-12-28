"""The files of FFmpeg 7.1.6 (third_party/ffmpeg) that its HEVC decoder is made of, for build.py and the tests. ihu/hevc/hevc.c stands in for
the rest of FFmpeg."""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
FF = os.path.join(ROOT, "third_party", "ffmpeg")
FLAGS = "-w -std=c11 -fno-math-errno -fbuiltin -ffunction-sections -fdata-sections -DHAVE_AV_CONFIG_H".split()
C = ["libavcodec/hevc/" + n + ".c" for n in "cabac data dsp filter hevcdec mvs parse pred ps refs sei".split()] + \
    ["libavcodec/" + n + ".c" for n in "h2645_parse h2645_sei h2645_vui h2645data aom_film_grain h274 container_fifo dovi_rpu dovi_rpudec "
                                       "cabac golomb videodsp refstruct threadprogress mathtables atsc_a53 profiles".split()] + \
    ["libavutil/log2_tab.c", "libavutil/reverse.c"]
ARM = ["libavcodec/arm/" + n for n in "hevcdsp_init_arm.c hevcdsp_init_neon.c hevcdsp_deblock_neon.S hevcdsp_idct_neon.S hevcdsp_qpel_neon.S "
                                     "hevcdsp_sao_neon.S videodsp_init_arm.c videodsp_init_armv5te.c videodsp_armv5te.S".split()]


def sources(arm, ff=FF):
    """FFmpeg's files, then ours"""
    return [os.path.join(ff, f) for f in C + (ARM if arm else [])] + [os.path.join(HERE, "hevc.c")] + ([os.path.join(HERE, "hevc_arm.S")] if arm else [])


def object_name(f):
    """libavcodec/cabac.c and libavcodec/hevc/cabac.c are two"""
    return os.path.basename(os.path.dirname(f)) + "_" + os.path.basename(f) + ".o"


def extra(f, ff=FF):
    """as FFmpeg's Makefile: the files of libavcodec/hevc find those of libavcodec"""
    return ["-I", os.path.join(ff, "libavcodec")] if os.path.basename(os.path.dirname(f)) == "hevc" else []


def include(ff=FF):
    return ["-I", HERE, "-I", os.path.join(HERE, "libc"), "-I", ff]
