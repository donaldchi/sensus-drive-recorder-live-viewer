/* json.h - reads JSON where it lies. A value is a pointer to its first character; 0 is "not there", and every function takes that. */
#pragma once
#include "util.h"
const char *js_get(const char *object, const char *key);
const char *js_first(const char *array);               /* the first thing in it */
const char *js_next(const char *value);                /* the one after this */
int js_text(const char *value, char *out, int cap);    /* the length; -1 and "": no text. Escapes other than \uXXXX above 127 are taken over */
int js_int(const char *value, int otherwise);          /* "12" in quotation marks counts too: cameras send both */
int js_is(const char *value, char kind);               /* '{', '[' or '"' */
