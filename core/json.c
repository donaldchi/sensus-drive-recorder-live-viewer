#include "json.h"

static const char *blank(const char *p) { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++; return p; }
static const char *text_end(const char *p)             /* p: at the quotation mark. After the closing one */
{
  for (p++; *p && *p != '"'; p++) if (*p == '\\' && p[1]) p++;
  return *p ? p + 1 : p;
}
static const char *skip(const char *p)                 /* after the value */
{
  int deep = 0;
  p = blank(p);
  if (*p == '"') return text_end(p);
  if (*p != '{' && *p != '[') { while (*p && *p != ',' && *p != '}' && *p != ']' && (u8)*p > ' ') p++; return p; }
  while (*p) {
    if (*p == '"') { p = text_end(p); continue; }
    if (*p == '{' || *p == '[') deep++;
    else if ((*p == '}' || *p == ']') && !--deep) return p + 1;
    p++;
  }
  return p;
}

int js_is(const char *v, char kind) { return v && *v == kind; }

const char *js_get(const char *o, const char *key)
{
  if (!js_is(o, '{')) return 0;
  for (o = blank(o + 1); *o == '"'; o = blank(o + 1)) {
    const char *name = o + 1, *k = key;
    while (*k && *name == *k) name++, k++;
    int same = !*k && *name == '"';
    o = blank(text_end(o));
    if (*o != ':') return 0;
    o = blank(o + 1);
    if (same) return *o ? o : 0;
    o = blank(skip(o));
    if (*o != ',') return 0;
  }
  return 0;
}

const char *js_first(const char *a)
{
  if (!js_is(a, '[')) return 0;
  a = blank(a + 1);
  return *a && *a != ']' ? a : 0;
}
const char *js_next(const char *v)
{
  if (!v) return 0;
  v = blank(skip(v));
  if (*v != ',') return 0;
  v = blank(v + 1);
  return *v && *v != ']' ? v : 0;
}

int js_text(const char *v, char *out, int cap)
{
  int n = 0;
  if (cap > 0) out[0] = 0;
  if (!js_is(v, '"')) return -1;
  for (v++; *v && *v != '"' && n < cap - 1; v++) {
    char c = *v;
    if (c == '\\' && v[1]) {
      c = *++v;
      if (c == 'n' || c == 't' || c == 'r' || c == 'b' || c == 'f') c = ' ';
      else if (c == 'u') {
        u32 x = 0;
        int i = 1;
        for (; i <= 4; i++) { char h = v[i]; int d = h >= '0' && h <= '9' ? h - '0' : (h | 32) >= 'a' && (h | 32) <= 'f' ? (h | 32) - 'a' + 10 : -1; if (d < 0) break; x = x * 16 + (u32)d; }
        v += i - 1;
        c = x > 31 && x < 127 ? (char)x : '?';
      }
    }
    out[n++] = c;
  }
  out[n] = 0;
  return n;
}

int js_int(const char *v, int otherwise) { return !v ? otherwise : str_int(*v == '"' ? v + 1 : v, otherwise); }
