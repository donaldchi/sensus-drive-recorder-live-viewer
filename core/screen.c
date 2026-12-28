/* screen.c - the camera's picture, two OpenGL ES 2 textures (brightness, and colour in pairs), drawn over Qt's own drawing.
 *
 * It runs inside Qt's afterRendering signal, with Qt's context current, and leaves every setting as it was. The
 * functions are looked up in the library that the unit's Qt itself uses. None that takes a float is called: the
 * unit's libraries want those in other registers than this compiler puts them. From CarPlay Core, and SensusAuto before that. */
#include "internal.h"

enum {
  TRIANGLE_STRIP = 5, UNSIGNED_BYTE = 0x1401, FLOAT = 0x1406, LUMINANCE = 0x1909, LUMINANCE_ALPHA = 0x190A, TEXTURE_2D = 0x0DE1, LINEAR = 0x2601, CLAMP = 0x812F,
  MAG = 0x2800, MIN = 0x2801, WRAP_S = 0x2802, WRAP_T = 0x2803, BLEND = 0x0BE2, DEPTH = 0x0B71, SCISSOR = 0x0C11, CULL = 0x0B44,
  STENCIL = 0x0B90, VIEWPORT = 0x0BA2, PROGRAM = 0x8B8D, ARRAY_BUFFER = 0x8892, ARRAY_BINDING = 0x8894, TEXTURE0 = 0x84C0,
  ACTIVE = 0x84E0, TEX_BINDING = 0x8069, ATTRIB_ENABLED = 0x8622, FRAGMENT = 0x8B30, VERTEX = 0x8B31, COMPILED = 0x8B81, LINKED = 0x8B82,
  ALIGNMENT = 0x0CF5
};

#define GL(X) \
  X(unsigned, CreateShader, (unsigned)) X(void, ShaderSource, (unsigned, int, const char *const *, const int *)) \
  X(void, CompileShader, (unsigned)) X(void, GetShaderiv, (unsigned, unsigned, int *)) X(void, GetShaderInfoLog, (unsigned, int, int *, char *)) \
  X(unsigned, CreateProgram, (void)) X(void, AttachShader, (unsigned, unsigned)) X(void, BindAttribLocation, (unsigned, unsigned, const char *)) \
  X(void, LinkProgram, (unsigned)) X(void, GetProgramiv, (unsigned, unsigned, int *)) X(void, UseProgram, (unsigned)) \
  X(int, GetUniformLocation, (unsigned, const char *)) X(void, Uniform1i, (int, int)) X(void, Uniform2fv, (int, int, const float *)) X(void, Uniform3fv, (int, int, const float *)) \
  X(void, GenTextures, (int, unsigned *)) X(void, BindTexture, (unsigned, unsigned)) X(void, ActiveTexture, (unsigned)) \
  X(void, TexParameteri, (unsigned, unsigned, int)) X(void, PixelStorei, (unsigned, int)) \
  X(void, TexImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *)) \
  X(void, TexSubImage2D, (unsigned, int, int, int, int, int, unsigned, unsigned, const void *)) \
  X(void, Viewport, (int, int, int, int)) X(void, GetIntegerv, (unsigned, int *)) X(unsigned char, IsEnabled, (unsigned)) \
  X(void, Enable, (unsigned)) X(void, Disable, (unsigned)) X(void, BindBuffer, (unsigned, unsigned)) \
  X(void, GetVertexAttribiv, (unsigned, unsigned, int *)) X(void, EnableVertexAttribArray, (unsigned)) X(void, DisableVertexAttribArray, (unsigned)) \
  X(void, VertexAttribPointer, (unsigned, int, unsigned, unsigned char, int, const void *)) X(void, DrawArrays, (unsigned, int, int)) \
  X(unsigned, GetError, (void))
#define X(ret, name, args) static ret (*gl##name) args;
GL(X)
#undef X

static volatile int px, py, pw, ph;
static int state;                                      /* 0 not set up, 1 ready, -1 it cannot be done */
static unsigned program[2];                            /* for the colours of small and of large pictures */
enum { SETS = 3 };
static struct { unsigned y, c; int w, h; } set[SETS];  /* a picture each */
static int in_set;                                     /* where the newest picture is */
static unsigned still_y, still_c; static int still_w, still_h;      /* the small window's picture */
static volatile int qx, qy, qw, qh;
volatile unsigned screen_drawn;

int screen_start(void)
{
  HANDLE dll = LoadLibraryW(L"libGLESv2.dll");
  if (!dll) { LOGE("[screen] libGLESv2.dll cannot be loaded, error %u", GetLastError()); return 0; }
#define X(ret, name, args) if (!(gl##name = GetProcAddressW(dll, L"gl" L## #name))) { LOGE("[screen] no gl%s", #name); return 0; }
  GL(X)
#undef X
  return 1;
}

void screen_place(int x, int y, int w, int h) { pw = 0; px = x; py = y; ph = h; pw = w; }
void screen_pip(int x, int y, int w, int h) { qw = 0; qx = x; qy = y; qh = h; qw = w; LOG("[screen] small window at %d,%d %dx%d", x, y, w, h); }

static const char vertex_text[] =
  "attribute highp vec2 p; varying highp vec2 v;"
  "void main() { v = vec2(p.x * 0.5 + 0.5, 0.5 - p.y * 0.5); gl_Position = vec4(p, 0.0, 1.0); }";
/* 16 to 235; BT.601 below 720 rows, BT.709 from there on, as is usual */
#define PICTURE(red, green_u, green_v, blue) \
  "uniform sampler2D y; uniform sampler2D c; varying highp vec2 v;" \
  "void main() {" \
  "  mediump float l = (texture2D(y, v).r - 0.0627) * 1.1644; mediump vec2 d = texture2D(c, v).ra - 0.502;" \
  "  gl_FragColor = vec4(l + " red " * d.y, l - " green_u " * d.x - " green_v " * d.y, l + " blue " * d.x, 1.0);" \
  "}"
static const char *const fragment_text[2] = { PICTURE("1.596", "0.3918", "0.813", "2.0172"), PICTURE("1.7927", "0.2132", "0.5329", "2.1124") };

static unsigned shader(unsigned kind, const char *text)
{
  static char why[256];
  int ok = 0;
  unsigned s = glCreateShader(kind);
  glShaderSource(s, 1, &text, 0);
  glCompileShader(s);
  glGetShaderiv(s, COMPILED, &ok);
  if (!ok) { glGetShaderInfoLog(s, sizeof why, 0, why); LOGE("[screen] shader: %s", why); }
  return ok ? s : 0;
}

static int make(int large)
{
  int ok = 0;
  unsigned v = shader(VERTEX, vertex_text), f = shader(FRAGMENT, fragment_text[large]);
  if (!v || !f) { LOGE("[screen] a shader does not compile"); return 0; }
  unsigned p = glCreateProgram();
  glAttachShader(p, v);
  glAttachShader(p, f);
  glBindAttribLocation(p, 0, "p");
  glLinkProgram(p);
  glGetProgramiv(p, LINKED, &ok);
  if (!ok) { LOGE("[screen] the shaders do not link"); return 0; }
  glUseProgram(p);
  glUniform1i(glGetUniformLocation(p, "y"), 0);
  glUniform1i(glGetUniformLocation(p, "c"), 1);
  program[large] = p;
  return 1;
}

static int set_up(void)
{
  if (!make(0) || !make(1)) return -1;
  for (int i = 0; i < SETS * 2 + 2; i++) {
    unsigned t;
    glGenTextures(1, &t);
    if (i >= SETS * 2) { if (i & 1) still_c = t; else still_y = t; }
    else if (i & 1) set[i / 2].c = t; else set[i / 2].y = t;
    glBindTexture(TEXTURE_2D, t);
    glTexParameteri(TEXTURE_2D, MIN, LINEAR);
    glTexParameteri(TEXTURE_2D, MAG, LINEAR);
    glTexParameteri(TEXTURE_2D, WRAP_S, CLAMP);
    glTexParameteri(TEXTURE_2D, WRAP_T, CLAMP);
  }
  LOG("[screen] set up, OpenGL error %u", glGetError());
  return 1;
}

void screen_draw(void)
{
  static const float corners[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
  static const unsigned switches[] = { BLEND, DEPTH, SCISSOR, CULL, STENCIL };
  static u32 told, slow;
  int fresh = 0, x = px, y = py, w = pw, h = ph, cw = 0, ch = 0, view[4], prog, buffer, unit, bound, bound1, attrib, align;
  unsigned char on[5];
  const u8 *uv = 0;
  if (state < 0 || w <= 0 || h <= 0) return;
  const u8 *luma = video_take(&uv, &cw, &ch, &fresh);
  if (!luma) return;
  u32 t = GetTickCount();
  if (cw * h > ch * w) { int all = h; h = (int)((u32)(w * ch) / (u32)cw); y += (all - h) / 2; }      /* as large as it fits, in the middle */
  else { int all = w; w = (int)((u32)(h * cw) / (u32)ch); x += (all - w) / 2; }

  glGetIntegerv(VIEWPORT, view);
  glGetIntegerv(PROGRAM, &prog);
  glGetIntegerv(ARRAY_BINDING, &buffer);
  glGetIntegerv(ACTIVE, &unit);
  glGetIntegerv(ALIGNMENT, &align);
  glActiveTexture(TEXTURE0 + 1);
  glGetIntegerv(TEX_BINDING, &bound1);
  glActiveTexture(TEXTURE0);
  glGetIntegerv(TEX_BINDING, &bound);
  glGetVertexAttribiv(0, ATTRIB_ENABLED, &attrib);
  for (int i = 0; i < 5; i++) if ((on[i] = glIsEnabled(switches[i]))) glDisable(switches[i]);

  int first = !state;
  if (first) state = set_up();
  if (state > 0) {
    glUseProgram(program[video_rows() >= 720]);
    glPixelStorei(ALIGNMENT, 4);
    if (fresh) in_set = (in_set + 1) % SETS;
    int s = in_set, news = cw != set[s].w || ch != set[s].h;
    glActiveTexture(TEXTURE0 + 1);
    glBindTexture(TEXTURE_2D, set[s].c);
    if (news) glTexImage2D(TEXTURE_2D, 0, LUMINANCE_ALPHA, cw / 2, ch / 2, 0, LUMINANCE_ALPHA, UNSIGNED_BYTE, uv);
    else if (fresh) glTexSubImage2D(TEXTURE_2D, 0, 0, 0, cw / 2, ch / 2, LUMINANCE_ALPHA, UNSIGNED_BYTE, uv);
    glActiveTexture(TEXTURE0);
    glBindTexture(TEXTURE_2D, set[s].y);
    if (news) glTexImage2D(TEXTURE_2D, 0, LUMINANCE, cw, ch, 0, LUMINANCE, UNSIGNED_BYTE, luma);
    else if (fresh) glTexSubImage2D(TEXTURE_2D, 0, 0, 0, cw, ch, LUMINANCE, UNSIGNED_BYTE, luma);
    if (news) { set[s].w = cw; set[s].h = ch; LOG("[screen] textures of %dx%d, OpenGL error %u", cw, ch, glGetError()); }
    glViewport(x, view[3] - y - h, w, h);            /* OpenGL counts from the bottom */
    glBindBuffer(ARRAY_BUFFER, 0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, FLOAT, 0, 0, corners);
    glDrawArrays(TRIANGLE_STRIP, 0, 4);
    if (fresh) { screen_drawn++; video_drawn(); }
    int sx = qx, sy = qy, sw = qw, sh = qh, tw = 0, th = 0, sfresh = 0;
    const u8 *suv = 0, *sl = sw > 0 && sh > 0 ? video_take_still(&suv, &tw, &th, &sfresh) : 0;
    if (sl) {                                          /* the small window: the other lens, as it was */
      int news2 = tw != still_w || th != still_h;
      if (tw * sh > th * sw) { int all = sh; sh = (int)((u32)(sw * th) / (u32)tw); sy += (all - sh) / 2; }
      else { int all = sw; sw = (int)((u32)(sh * tw) / (u32)th); sx += (all - sw) / 2; }
      glActiveTexture(TEXTURE0 + 1);
      glBindTexture(TEXTURE_2D, still_c);
      if (news2) glTexImage2D(TEXTURE_2D, 0, LUMINANCE_ALPHA, tw / 2, th / 2, 0, LUMINANCE_ALPHA, UNSIGNED_BYTE, suv);
      else if (sfresh) glTexSubImage2D(TEXTURE_2D, 0, 0, 0, tw / 2, th / 2, LUMINANCE_ALPHA, UNSIGNED_BYTE, suv);
      glActiveTexture(TEXTURE0);
      glBindTexture(TEXTURE_2D, still_y);
      if (news2) glTexImage2D(TEXTURE_2D, 0, LUMINANCE, tw, th, 0, LUMINANCE, UNSIGNED_BYTE, sl);
      else if (sfresh) glTexSubImage2D(TEXTURE_2D, 0, 0, 0, tw, th, LUMINANCE, UNSIGNED_BYTE, sl);
      still_w = tw; still_h = th;
      glViewport(sx, view[3] - sy - sh, sw, sh);
      glDrawArrays(TRIANGLE_STRIP, 0, 4);
      if (news2) LOG("[screen] the still drawn: %dx%d at %d,%d %dx%d, OpenGL error %u", tw, th, sx, sy, sw, sh, glGetError());
    }
    if (first) LOG("[screen] first picture drawn at %d,%d %dx%d, window %dx%d, OpenGL error %u", x, y, w, h, view[2], view[3], glGetError());
  }

  if (!attrib) glDisableVertexAttribArray(0);
  for (int i = 0; i < 5; i++) if (on[i]) glEnable(switches[i]);
  glPixelStorei(ALIGNMENT, align);
  glActiveTexture(TEXTURE0 + 1);
  glBindTexture(TEXTURE_2D, (unsigned)bound1);
  glActiveTexture(TEXTURE0);
  glBindTexture(TEXTURE_2D, (unsigned)bound);
  glActiveTexture((unsigned)unit);
  glBindBuffer(ARRAY_BUFFER, (unsigned)buffer);
  glUseProgram((unsigned)prog);
  glViewport(view[0], view[1], view[2], view[3]);
  t = GetTickCount() - t;
  if (t > 25) slow++;
  if (++told == 600) { LOGD("[screen] of 600 pictures %u took more than 25 ms to hand to OpenGL", slow); told = slow = 0; }
}

