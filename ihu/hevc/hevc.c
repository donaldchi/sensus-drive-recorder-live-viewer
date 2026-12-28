/* hevc.c - what FFmpeg's HEVC decoder needs from the rest of FFmpeg, made small (see hevc.h): memory with a limit, buffers and pictures
 * that count their users, packets that go in one at a time, and nothing where other formats, threads, hardware, side data or messages
 * would be served. Written for this app; FFmpeg's own files in third_party/ffmpeg are unchanged. */
#include "config.h"
#include "libavutil/buffer.h"
#include "libavutil/buffer_internal.h"
#include "libavutil/cpu.h"
#include "libavutil/fifo.h"
#include "libavutil/frame.h"
#include "libavutil/imgutils.h"
#include "libavutil/mem.h"
#include "libavutil/pixdesc.h"
#include "libavcodec/avcodec.h"
#include "libavcodec/codec_internal.h"
#include "libavcodec/decode.h"
#include "libavcodec/internal.h"
#include "libavcodec/progressframe.h"
#include "libavcodec/refstruct.h"
#include "libavcodec/threadprogress.h"
#include "hevc.h"

void *ihu_alloc(size_t n);                              /* zeroed */
void ihu_free(void *p);
extern const FFCodec ff_hevc_decoder;

/* ---- memory: each block is in a list, so that hevc_close frees what a decoder that broke off has left ---- */
typedef struct block { struct block *next, **self; size_t n; void *raw; } block;
enum { ALIGN = 64, HEAD = (sizeof(block) + ALIGN - 1) & ~(ALIGN - 1) };
static block *blocks;
unsigned hevc_used, hevc_most;
#define BLOCK(p) ((block *)((uint8_t *)(p) - HEAD))

void *av_mallocz(size_t n)
{
  if (n > HEVC_ROOM || hevc_used + n > HEVC_ROOM) return 0;
  uint8_t *raw = ihu_alloc(n + HEAD + ALIGN);
  if (!raw) return 0;
  block *b = (block *)(((uintptr_t)raw + ALIGN - 1) & ~(uintptr_t)(ALIGN - 1));
  b->raw = raw; b->n = n; b->next = blocks; b->self = &blocks;
  if (blocks) blocks->self = &b->next;
  blocks = b; hevc_used += n;
  if (hevc_used > hevc_most) hevc_most = hevc_used;
  return (uint8_t *)b + HEAD;
}
void av_free(void *p)
{
  if (!p) return;
  block *b = BLOCK(p);
  *b->self = b->next;
  if (b->next) b->next->self = b->self;
  hevc_used -= b->n;
  ihu_free(b->raw);
}
static int times(size_t a, size_t b, size_t *n) { return !__builtin_mul_overflow(a, b, n); }
void *av_malloc(size_t n) { return av_mallocz(n); }
void *av_calloc(size_t a, size_t b) { size_t n; return times(a, b, &n) ? av_mallocz(n) : 0; }
void *av_malloc_array(size_t a, size_t b) { return av_calloc(a, b); }
void *av_mallocz_array(size_t a, size_t b) { return av_calloc(a, b); }
void av_freep(void *at) { void *p; memcpy(&p, at, sizeof p); memset(at, 0, sizeof p); av_free(p); }
void *av_realloc(void *p, size_t n)
{
  void *q = n ? av_mallocz(n) : 0;
  if (p && q) memcpy(q, p, BLOCK(p)->n < n ? BLOCK(p)->n : n);
  if (q || !n) av_free(p);
  return q;
}
void *av_realloc_f(void *p, size_t a, size_t b) { size_t n; void *q = times(a, b, &n) ? av_realloc(p, n) : 0; if (!q) av_free(p); return q; }
void *av_realloc_array(void *p, size_t a, size_t b) { size_t n; return times(a, b, &n) ? av_realloc(p, n) : 0; }
int av_reallocp(void *at, size_t n) { void *p; memcpy(&p, at, sizeof p); void *q = av_realloc(p, n); if (!q && n) { av_freep(at); return AVERROR(ENOMEM); } memcpy(at, &q, sizeof q); return 0; }
int av_reallocp_array(void *at, size_t a, size_t b) { size_t n; return times(a, b, &n) ? av_reallocp(at, n) : AVERROR(ENOMEM); }
void *av_fast_realloc(void *p, unsigned *size, size_t need)
{
  if (need <= *size) return p;
  need += need / 16 + 32;
  void *q = av_realloc(p, need);
  *size = q ? (unsigned)need : 0;
  return q;
}
void av_fast_mallocz(void *at, unsigned *size, size_t need)
{
  if (need <= *size) return;
  av_freep(at);
  need += need / 16 + 32;
  void *q = av_mallocz(need);
  memcpy(at, &q, sizeof q);
  *size = q ? (unsigned)need : 0;
}
void av_fast_malloc(void *at, unsigned *size, size_t need) { av_fast_mallocz(at, size, need); }
void *av_memdup(const void *p, size_t n) { void *q = p ? av_malloc(n) : 0; if (q) memcpy(q, p, n); return q; }
void av_memcpy_backptr(uint8_t *to, int back, int n) { for (const uint8_t *from = to - back; n > 0; n--) *to++ = *from++; }

/* ---- buffers that count their users ---- */
static void plain_free(void *opaque, uint8_t *data) { av_free(data); }
AVBufferRef *av_buffer_create(uint8_t *data, size_t size, void (*gone)(void *, uint8_t *), void *opaque, int flags)
{
  AVBuffer *b = av_mallocz(sizeof *b);
  AVBufferRef *r = b ? av_mallocz(sizeof *r) : 0;
  if (!r) { av_free(b); return 0; }
  b->data = data; b->size = size; b->free = gone ? gone : plain_free; b->opaque = opaque; b->refcount = 1; b->flags = flags;
  r->buffer = b; r->data = data; r->size = size;
  return r;
}
AVBufferRef *av_buffer_alloc(size_t n) { uint8_t *p = av_malloc(n); AVBufferRef *r = p ? av_buffer_create(p, n, 0, 0, 0) : 0; if (!r) av_free(p); return r; }
AVBufferRef *av_buffer_allocz(size_t n) { return av_buffer_alloc(n); }
AVBufferRef *av_buffer_ref(const AVBufferRef *from)
{
  AVBufferRef *r = av_mallocz(sizeof *r);
  if (!r) return 0;
  *r = *from;
  from->buffer->refcount++;
  return r;
}
void av_buffer_unref(AVBufferRef **at)
{
  AVBufferRef *r = *at;
  if (!r) return;
  *at = 0;
  AVBuffer *b = r->buffer;
  av_free(r);
  if (--b->refcount == 0) { b->free(b->opaque, b->data); av_free(b); }
}
int av_buffer_is_writable(const AVBufferRef *r) { return r->buffer->refcount == 1; }
int av_buffer_get_ref_count(const AVBufferRef *r) { return (int)r->buffer->refcount; }
int av_buffer_replace(AVBufferRef **to, const AVBufferRef *from)
{
  if (*to && from && (*to)->buffer == from->buffer && (*to)->data == from->data && (*to)->size == from->size) return 0;
  av_buffer_unref(to);
  if (!from) return 0;
  *to = av_buffer_ref(from);
  return *to ? 0 : AVERROR(ENOMEM);
}

/* ---- pictures ---- */
static void defaults(AVFrame *f)
{
  memset(f, 0, sizeof *f);
  f->pts = f->pkt_dts = f->best_effort_timestamp = AV_NOPTS_VALUE;
  f->sample_aspect_ratio = (AVRational){ 0, 1 };
  f->format = -1;
  f->extended_data = f->data;
  f->color_primaries = AVCOL_PRI_UNSPECIFIED; f->color_trc = AVCOL_TRC_UNSPECIFIED; f->colorspace = AVCOL_SPC_UNSPECIFIED;
  f->color_range = AVCOL_RANGE_UNSPECIFIED; f->chroma_location = AVCHROMA_LOC_UNSPECIFIED;
}
AVFrame *av_frame_alloc(void) { AVFrame *f = av_mallocz(sizeof *f); if (f) defaults(f); return f; }
void av_frame_unref(AVFrame *f)
{
  if (!f) return;
  for (int i = 0; i < AV_NUM_DATA_POINTERS; i++) av_buffer_unref(&f->buf[i]);
  av_buffer_unref(&f->opaque_ref); av_buffer_unref(&f->private_ref); av_buffer_unref(&f->hw_frames_ctx);
  defaults(f);
}
void av_frame_free(AVFrame **at) { if (*at) { av_frame_unref(*at); av_freep(at); } }
int av_frame_ref(AVFrame *to, const AVFrame *from)
{
  *to = *from;                                         /* no side data is ever made: nothing to copy of it */
  to->side_data = 0; to->nb_side_data = 0; to->opaque_ref = to->private_ref = to->hw_frames_ctx = 0; to->extended_buf = 0; to->nb_extended_buf = 0;
  to->extended_data = to->data;
  for (int i = 0; i < AV_NUM_DATA_POINTERS; i++)
    if (from->buf[i] && !(to->buf[i] = av_buffer_ref(from->buf[i]))) { av_frame_unref(to); return AVERROR(ENOMEM); }
  return 0;
}
void av_frame_move_ref(AVFrame *to, AVFrame *from) { *to = *from; to->extended_data = to->data; defaults(from); }
int av_frame_replace(AVFrame *to, const AVFrame *from) { av_frame_unref(to); return from->buf[0] ? av_frame_ref(to, from) : 0; }
AVFrameSideData *av_frame_get_side_data(const AVFrame *f, enum AVFrameSideDataType t) { return 0; }
AVFrameSideData *av_frame_new_side_data(AVFrame *f, enum AVFrameSideDataType t, size_t n) { return 0; }
AVFrameSideData *av_frame_new_side_data_from_buf(AVFrame *f, enum AVFrameSideDataType t, AVBufferRef *b) { av_buffer_unref(&b); return 0; }
void av_frame_remove_side_data(AVFrame *f, enum AVFrameSideDataType t) { }
int ff_frame_new_side_data(const AVCodecContext *c, AVFrame *f, enum AVFrameSideDataType t, size_t n, AVFrameSideData **sd) { if (sd) *sd = 0; return 0; }
int ff_frame_new_side_data_from_buf(const AVCodecContext *c, AVFrame *f, enum AVFrameSideDataType t, AVBufferRef **b) { av_buffer_unref(b); return 0; }

/* the planes of a picture: one block, rows a multiple of 64 bytes and 32 more, and 64 rows more than the picture, for the decoder's
 * reads past the edge */
static int get_buffer(AVCodecContext *c, AVFrame *f)
{
  const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(c->pix_fmt);
  if (!d || c->width <= 0 || c->height <= 0 || c->width > HEVC_WIDEST || c->height > HEVC_HIGHEST) return AVERROR(EINVAL);
  int bytes = d->comp[0].step, w = c->coded_width > c->width ? c->coded_width : c->width, h = c->coded_height > c->height ? c->coded_height : c->height;
  int row = ((w * bytes + 63) & ~63) + 64, rows = ((h + 63) & ~63) + 64;
  int crow = ((((w + (1 << d->log2_chroma_w) - 1) >> d->log2_chroma_w) * bytes + 63) & ~63) + 64, crows = (rows >> d->log2_chroma_h) + 32;
  int planes = d->nb_components >= 3 ? 3 : 1;
  size_t n = (size_t)row * rows + (planes > 1 ? 2 * (size_t)crow * crows : 0) + 256;
  AVBufferRef *b = av_buffer_alloc(n);
  if (!b) return AVERROR(ENOMEM);
  f->buf[0] = b;
  f->data[0] = b->data + 32 * row + 64; f->linesize[0] = row;
  if (planes > 1) {
    uint8_t *u = b->data + (size_t)row * rows, *v = u + (size_t)crow * crows;
    f->data[1] = u + 16 * crow + 64; f->data[2] = v + 16 * crow + 64; f->linesize[1] = f->linesize[2] = crow;
  }
  f->extended_data = f->data;
  f->width = w; f->height = h; f->format = c->pix_fmt;      /* the coded size, as FFmpeg's own: crop_* say what is shown (hevc_decode) */
  return 0;
}
int ff_get_buffer(AVCodecContext *c, AVFrame *f, int flags) { return get_buffer(c, f); }
int ff_thread_get_buffer(AVCodecContext *c, AVFrame *f, int flags) { return get_buffer(c, f); }

/* ProgressFrame: a picture that several places keep, counted by FFmpeg's refstruct. One thread: its progress is never waited for */
typedef struct ProgressInternal { ThreadProgress progress; AVFrame *f; } ProgressInternal;
static void progress_gone(FFRefStructOpaque o, void *obj) { ProgressInternal *p = obj; av_frame_free(&p->f); }
int ff_progress_frame_alloc(AVCodecContext *c, ProgressFrame *f)
{
  ProgressInternal *p = ff_refstruct_alloc_ext(sizeof *p, 0, 0, progress_gone);
  if (!p) return AVERROR(ENOMEM);
  if (!(p->f = av_frame_alloc())) { ff_refstruct_unref(&p); return AVERROR(ENOMEM); }
  f->progress = p; f->f = p->f;
  return 0;
}
int ff_progress_frame_get_buffer(AVCodecContext *c, ProgressFrame *f, int flags)
{
  int r;
  if (!f->f && (r = ff_progress_frame_alloc(c, f)) < 0) return r;
  if ((r = get_buffer(c, f->progress->f)) < 0) { f->f = 0; ff_refstruct_unref(&f->progress); }
  return r;
}
void ff_progress_frame_ref(ProgressFrame *to, const ProgressFrame *from) { to->f = from->f; to->progress = ff_refstruct_ref(from->progress); }
void ff_progress_frame_unref(ProgressFrame *f) { f->f = 0; ff_refstruct_unref(&f->progress); }
void ff_progress_frame_replace(ProgressFrame *to, const ProgressFrame *from) { if (to == from) return; ff_progress_frame_unref(to); if (from->f) ff_progress_frame_ref(to, from); }
void ff_progress_frame_report(ProgressFrame *f, int n) { }
void ff_progress_frame_await(const ProgressFrame *f, int n) { }

/* ---- what the decoder asks of its context ---- */
int ff_set_dimensions(AVCodecContext *c, int w, int h)
{
  if (w <= 0 || h <= 0 || w > HEVC_WIDEST || h > HEVC_HIGHEST) { c->width = c->height = 0; return AVERROR(EINVAL); }
  c->width = c->coded_width = w; c->height = c->coded_height = h;
  return 0;
}
int ff_set_sar(AVCodecContext *c, AVRational sar) { c->sample_aspect_ratio = sar; return 0; }
int ff_get_format(AVCodecContext *c, const enum AVPixelFormat *list)
{
  enum AVPixelFormat f = AV_PIX_FMT_NONE;
  for (; *list != AV_PIX_FMT_NONE; list++) f = *list;  /* hardware first, if any; the plain one last */
  return f;
}
int av_image_check_size(unsigned w, unsigned h, int level, void *log) { return w && h && w <= HEVC_WIDEST && h <= HEVC_HIGHEST ? 0 : AVERROR(EINVAL); }
int av_image_check_size2(unsigned w, unsigned h, int64_t most, enum AVPixelFormat f, int level, void *log) { return av_image_check_size(w, h, level, log); }
int av_reduce(int *num, int *den, int64_t n, int64_t d, int64_t most)      /* the frame rate of the VUI: a fraction made small */
{
  int64_t a = n < 0 ? -n : n, b = d < 0 ? -d : d;
  while (b) { int64_t t = a % b; a = b; b = t; }
  if (a > 1) { n /= a; d /= a; }
  while (n > most || d > most || n < -most) { n /= 2; d /= 2; }
  *num = (int)n; *den = (int)d;
  return 1;
}
int av_image_check_sar(unsigned w, unsigned h, AVRational sar) { return sar.num > 0 && sar.den > 0 ? 0 : -1; }

/* the pixel formats of 8 and 10 bits that the decoder may choose */
static const AVPixFmtDescriptor FORMATS[] = {
#define F(n, cw, ch, k, s) { .name = n, .nb_components = k, .log2_chroma_w = cw, .log2_chroma_h = ch, .flags = AV_PIX_FMT_FLAG_PLANAR, \
  .comp = { { 0, s, 0, 0, s * 8 - (s == 2 ? 6 : 0) }, { 1, s, 0, 0, s * 8 - (s == 2 ? 6 : 0) }, { 2, s, 0, 0, s * 8 - (s == 2 ? 6 : 0) } } }
  F("yuv420p", 1, 1, 3, 1), F("yuv422p", 1, 0, 3, 1), F("yuv444p", 0, 0, 3, 1), F("gray", 0, 0, 1, 1), F("yuv420p10le", 1, 1, 3, 2),
};
const AVPixFmtDescriptor *av_pix_fmt_desc_get(enum AVPixelFormat f)
{
  switch (f) {
  case AV_PIX_FMT_YUV420P: case AV_PIX_FMT_YUVJ420P: return &FORMATS[0];
  case AV_PIX_FMT_YUV422P: case AV_PIX_FMT_YUVJ422P: return &FORMATS[1];
  case AV_PIX_FMT_YUV444P: case AV_PIX_FMT_YUVJ444P: return &FORMATS[2];
  case AV_PIX_FMT_GRAY8: return &FORMATS[3];
  case AV_PIX_FMT_YUV420P10LE: return &FORMATS[4];
  default: return 0;
  }
}
int av_pix_fmt_get_chroma_sub_sample(enum AVPixelFormat f, int *x, int *y)
{
  const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(f);
  if (!d) return AVERROR(ENOSYS);
  *x = d->log2_chroma_w; *y = d->log2_chroma_h;
  return 0;
}
const char *av_get_pix_fmt_name(enum AVPixelFormat f) { const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(f); return d ? d->name : 0; }
int av_get_cpu_flags(void) { return ARCH_ARM ? AV_CPU_FLAG_ARMV5TE | AV_CPU_FLAG_ARMV6 | AV_CPU_FLAG_ARMV6T2 | AV_CPU_FLAG_VFP | AV_CPU_FLAG_VFPV3 | AV_CPU_FLAG_NEON : 0; }

/* ---- messages: there is nobody to read them ---- */
void av_log(void *who, int level, const char *f, ...) { }
void av_vlog(void *who, int level, const char *f, va_list ap) { }
void av_log_once(void *who, int first, int then, int *state, const char *f, ...) { }
void avpriv_request_sample(void *who, const char *f, ...) { }
void avpriv_report_missing_feature(void *who, const char *f, ...) { }
const char *av_default_item_name(void *p) { return ""; }
char av_get_picture_type_char(enum AVPictureType t) { return '?'; }

/* ---- side data of every kind: never made, the decoder goes on without it ---- */
AVFrameSideData *av_frame_side_data_add(AVFrameSideData ***sd, int *n, enum AVFrameSideDataType t, AVBufferRef **b, unsigned flags) { av_buffer_unref(b); return 0; }
struct AVStereo3D *av_stereo3d_create_side_data(AVFrame *f) { return 0; }
struct AVFilmGrainParams *av_film_grain_params_alloc(size_t *n) { return 0; }
struct AVFilmGrainParams *av_film_grain_params_create_side_data(AVFrame *f) { return 0; }
struct AVDOVIMetadata *av_dovi_metadata_alloc(size_t *n) { return 0; }
void av_display_rotation_set(int32_t m[9], double angle) { }
void av_display_matrix_flip(int32_t m[9], int h, int v) { }
const uint32_t *av_crc_get_table(int id) { return 0; }      /* Dolby Vision's only: its data are not checked */
uint32_t av_crc(const uint32_t *t, uint32_t crc, const uint8_t *p, size_t n) { return 0; }

const AVPacketSideData *ff_get_coded_side_data(const AVCodecContext *c, enum AVPacketSideDataType t) { return 0; }
int ff_frame_new_side_data_from_buf_ext(const AVCodecContext *c, AVFrameSideData ***sd, int *n, enum AVFrameSideDataType t, AVBufferRef **b) { av_buffer_unref(b); return 0; }
int ff_decode_mastering_display_new_ext(const AVCodecContext *c, AVFrameSideData ***sd, int *n, struct AVMasteringDisplayMetadata **m) { *m = 0; return 0; }
int ff_decode_content_light_new_ext(const AVCodecContext *c, AVFrameSideData ***sd, int *n, struct AVContentLightMetadata **m) { *m = 0; return 0; }
struct AVDynamicHDRPlus *av_dynamic_hdr_plus_alloc(size_t *n) { return 0; }
int av_dynamic_hdr_plus_from_t35(struct AVDynamicHDRPlus *h, const uint8_t *p, size_t n) { return AVERROR(ENOSYS); }
struct AVDynamicHDRVivid *av_dynamic_hdr_vivid_alloc(size_t *n) { return 0; }
int ff_parse_itu_t_t35_to_dynamic_hdr_vivid(struct AVDynamicHDRVivid *h, const uint8_t *p, int n) { return AVERROR(ENOSYS); }
const struct AVFilmGrainParams *av_film_grain_params_select(const AVFrame *f) { return 0; }
/* the check sum of a picture (SEI): only with AV_EF_CRCCHECK, which is off; the decoder wants the context to exist */
struct AVMD5 *av_md5_alloc(void) { return av_mallocz(128); }
void av_md5_init(struct AVMD5 *c) { }
void av_md5_update(struct AVMD5 *c, const uint8_t *p, size_t n) { }
void av_md5_final(struct AVMD5 *c, uint8_t *dst) { memset(dst, 0, 16); }
void ff_bswapdsp_init(struct BswapDSPContext *c) { }
const char *av_color_primaries_name(enum AVColorPrimaries v) { return "?"; }
const char *av_color_transfer_name(enum AVColorTransferCharacteristic v) { return "?"; }
const char *av_color_space_name(enum AVColorSpace v) { return "?"; }
void av_strlcatf(char *to, size_t n, const char *f, ...) { }

struct AVAmbientViewingEnvironment *av_ambient_viewing_environment_alloc(size_t *n) { return 0; }
int av_dict_set(AVDictionary **d, const char *k, const char *v, int flags) { return 0; }
uint32_t av_timecode_get_smpte(AVRational rate, int drop, int hh, int mm, int ss, int ff) { return 0; }
char *av_timecode_make_smpte_tc_string2(char *buf, AVRational rate, uint32_t tc, int prevent_df, int skip_field) { if (buf) *buf = 0; return buf; }
void ff_thread_finish_setup(AVCodecContext *c) { }
int av_frame_copy_props(AVFrame *to, const AVFrame *from)      /* what a picture says about itself, not its planes */
{
  to->pts = from->pts; to->pkt_dts = from->pkt_dts; to->duration = from->duration; to->flags = from->flags; to->pict_type = from->pict_type;
  to->sample_aspect_ratio = from->sample_aspect_ratio; to->crop_top = from->crop_top; to->crop_bottom = from->crop_bottom;
  to->crop_left = from->crop_left; to->crop_right = from->crop_right; to->color_range = from->color_range; to->colorspace = from->colorspace;
  to->color_primaries = from->color_primaries; to->color_trc = from->color_trc; to->chroma_location = from->chroma_location;
  return 0;
}

/* 64-bit division, which the compiler leaves to the run time: the quotient in r0:r1 and the remainder in r2:r3 (hevc_arm.S) */
uint64_t hevc_udivmod64(uint64_t n, uint64_t d, uint64_t *rem)
{
  uint64_t q = 0, r = 0;
  if (!d) { *rem = 0; return ~(uint64_t)0; }
  if (!(n >> 32) && !(d >> 32)) { *rem = (uint32_t)n % (uint32_t)d; return (uint32_t)n / (uint32_t)d; }
  for (int i = 63; i >= 0; i--) { r = r << 1 | (n >> i & 1); if (r >= d) { r -= d; q |= (uint64_t)1 << i; } }
  *rem = r;
  return q;
}
int64_t hevc_sdivmod64(int64_t n, int64_t d, int64_t *rem)
{
  uint64_t r, q = hevc_udivmod64(n < 0 ? 0 - (uint64_t)n : (uint64_t)n, d < 0 ? 0 - (uint64_t)d : (uint64_t)d, &r);
  *rem = n < 0 ? -(int64_t)r : (int64_t)r;
  return (n < 0) != (d < 0) ? -(int64_t)q : (int64_t)q;
}

AVFrameSideData *av_frame_side_data_new(AVFrameSideData ***sd, int *n, enum AVFrameSideDataType t, size_t size, unsigned flags) { return 0; }
int ff_hwaccel_frame_priv_alloc(AVCodecContext *c, void **p) { return 0; }
int av_size_mult(size_t a, size_t b, size_t *r) { return times(a, b, r) ? 0 : AVERROR(EINVAL); }

/* the little of the C library that FFmpeg's decoder calls and the unit's run time (ihu/openihu/crt) has not */
int abs(int v) { return v < 0 ? -v : v; }
void abort(void) { for (;;) ; }                         /* av_assert0: never in a working decoder */
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) { for (; n && *a && *a == *b; n--) a++, b++; return n ? (unsigned char)*a - (unsigned char)*b : 0; }
char *strchr(const char *s, int c) { for (; *s; s++) if (*s == (char)c) return (char *)s; return c ? 0 : (char *)s; }
int errno;

/* ---- small helpers ---- */
void av_fast_padded_malloc(void *at, unsigned *size, size_t need)
{
  uint8_t *p; memcpy(&p, at, sizeof p);
  if (need > SIZE_MAX - AV_INPUT_BUFFER_PADDING_SIZE) { av_freep(at); *size = 0; return; }
  av_fast_mallocz(at, size, need + AV_INPUT_BUFFER_PADDING_SIZE);
  memcpy(&p, at, sizeof p);
  if (p) memset(p + need, 0, AV_INPUT_BUFFER_PADDING_SIZE);
}
int av_buffer_realloc(AVBufferRef **at, size_t n)
{
  AVBufferRef *r = *at, *b = av_buffer_alloc(n);
  if (!b) return AVERROR(ENOMEM);
  if (r) { memcpy(b->data, r->data, r->size < n ? r->size : n); av_buffer_unref(at); }
  *at = b;
  return 0;
}
void av_image_copy_plane(uint8_t *to, int to_row, const uint8_t *from, int from_row, int bytes, int rows)
{
  for (; rows > 0; rows--, to += to_row, from += from_row) memcpy(to, from, (size_t)bytes);
}
struct AVFifo { uint8_t *p; size_t each, room, first, n; int grow; };      /* room and n in elements */
AVFifo *av_fifo_alloc2(size_t n, size_t each, unsigned flags)
{
  AVFifo *f = each ? av_mallocz(sizeof *f) : 0;
  if (!f) return 0;
  f->each = each; f->room = n ? n : 1; f->grow = flags & AV_FIFO_FLAG_AUTO_GROW;
  if (!(f->p = av_calloc(f->room, each))) av_freep(&f);
  return f;
}
size_t av_fifo_can_read(const AVFifo *f) { return f->n; }
int av_fifo_write(AVFifo *f, const void *from, size_t n)
{
  if (f->n + n > f->room) {
    if (!f->grow) return AVERROR(ENOSPC);
    size_t room = (f->n + n) * 2;
    uint8_t *q = av_calloc(room, f->each);
    if (!q) return AVERROR(ENOMEM);
    for (size_t i = 0; i < f->n; i++) memcpy(q + i * f->each, f->p + (f->first + i) % f->room * f->each, f->each);
    av_free(f->p); f->p = q; f->room = room; f->first = 0;
  }
  for (size_t i = 0; i < n; i++) memcpy(f->p + (f->first + f->n + i) % f->room * f->each, (const uint8_t *)from + i * f->each, f->each);
  f->n += n;
  return 0;
}
int av_fifo_read(AVFifo *f, void *to, size_t n)
{
  if (n > f->n) return AVERROR(EINVAL);
  for (size_t i = 0; i < n; i++) memcpy((uint8_t *)to + i * f->each, f->p + (f->first + i) % f->room * f->each, f->each);
  f->first = (f->first + n) % f->room; f->n -= n;
  return 0;
}
void av_fifo_freep2(AVFifo **at) { if (*at) { av_free((*at)->p); av_freep(at); } }

/* the run-time helpers that the compiler calls for 64-bit integers and floats; made of 32-bit conversions, which the processor has */
float __i64tos(int64_t v) { int neg = v < 0; uint64_t u = neg ? 0 - (uint64_t)v : (uint64_t)v; float f = (float)(uint32_t)(u >> 32) * 4294967296.0f + (float)(uint32_t)u; return neg ? -f : f; }
uint64_t __stou64(float f) { if (!(f > 0)) return 0; uint32_t hi = (uint32_t)(f / 4294967296.0f); return (uint64_t)hi << 32 | (uint32_t)(f - (float)hi * 4294967296.0f); }
int64_t __stoi64(float f) { return f < 0 ? -(int64_t)__stou64(-f) : (int64_t)__stou64(f); }

/* ---- one packet at a time ---- */
static AVCodecContext *ctx;
static AVPacket packet;
static int packet_ready;
static AVFrame *out;
int ff_decode_get_packet(AVCodecContext *c, AVPacket *p)
{
  if (!packet_ready) return AVERROR(EAGAIN);
  packet_ready = 0;
  *p = packet;
  return 0;
}
void av_packet_unref(AVPacket *p) { memset(p, 0, sizeof *p); p->pts = p->dts = AV_NOPTS_VALUE; }
uint8_t *av_packet_get_side_data(const AVPacket *p, enum AVPacketSideDataType t, size_t *n) { if (n) *n = 0; return 0; }

int hevc_open(void)
{
  hevc_close();
  ctx = av_mallocz(sizeof *ctx);
  AVCodecInternal *in = av_mallocz(sizeof *in);
  if (!ctx || !in) { av_free(in); hevc_close(); return 0; }
  ctx->internal = in;
  in->in_pkt = av_mallocz(sizeof *in->in_pkt);
  ctx->codec = &ff_hevc_decoder.p; ctx->codec_type = AVMEDIA_TYPE_VIDEO; ctx->codec_id = AV_CODEC_ID_HEVC;
  ctx->priv_data = av_mallocz(ff_hevc_decoder.priv_data_size);
  ctx->pix_fmt = AV_PIX_FMT_NONE; ctx->sw_pix_fmt = AV_PIX_FMT_NONE;
  ctx->time_base = (AVRational){ 0, 1 }; ctx->framerate = (AVRational){ 0, 1 }; ctx->pkt_timebase = (AVRational){ 0, 1 };
  ctx->thread_count = 1; ctx->apply_cropping = 1;
  out = av_frame_alloc();
  if (!in->in_pkt || !ctx->priv_data || !out || ff_hevc_decoder.init(ctx) < 0) { hevc_close(); return 0; }
  return 1;
}

int hevc_decode(const unsigned char *p, int n, hevc_picture *pic)
{
  if (!ctx) return -1;
  av_packet_unref(&packet);
  packet.data = (uint8_t *)p; packet.size = n;
  packet_ready = 1;
  av_frame_unref(out);
  int r = ff_hevc_decoder.cb.receive_frame(ctx, out);
  packet_ready = 0;
  if (r == AVERROR(EAGAIN)) return 0;
  if (r < 0 || !out->data[0]) return r < 0 ? r : -1;
  const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(out->format);
  int x = (int)out->crop_left, y = (int)out->crop_top, cx = d ? x >> d->log2_chroma_w : 0, cy = d ? y >> d->log2_chroma_h : 0;
  pic->y = out->data[0] + y * out->linesize[0] + x;
  pic->u = out->data[1] ? out->data[1] + cy * out->linesize[1] + cx : 0;
  pic->v = out->data[2] ? out->data[2] + cy * out->linesize[2] + cx : 0;
  pic->y_row = out->linesize[0]; pic->uv_row = out->linesize[1];
  pic->w = out->width - (int)(out->crop_left + out->crop_right); pic->h = out->height - (int)(out->crop_top + out->crop_bottom);
  return 1;
}

void hevc_close(void)
{
  if (ctx && ctx->priv_data) ff_hevc_decoder.close(ctx);
  ctx = 0; out = 0; packet_ready = 0;
  while (blocks) av_free((uint8_t *)blocks + HEAD);      /* also what a decoder that broke off has left */
  hevc_used = 0;
}
