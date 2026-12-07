/* Drawing styles shared with the assembly overlay. */
#pragma once
#include "draw.h"
#include "ov_layout.inc"
#include <stddef.h>

typedef struct {
    int tool;
    uint32_t color;
    int size;
    POINT *pt;
    int npt, cap;
    WCHAR *text;
    int ntext;
    union { int num, fill; };
} OvAnno;

_Static_assert(sizeof(OvAnno) == AN_BYTES, "annotation layout");
_Static_assert(offsetof(OvAnno, pt) == AN_PT, "annotation points");
_Static_assert(offsetof(OvAnno, fill) == AN_FILL, "annotation fill");

void ov_style_begin(OvAnno *a);
bool ov_style_command(int id);
void ov_style_sample(POINT p);
uint64_t ov_style_key(void);
bool ov_style_active(int id);
bool ov_style_button(const Surf *s, int id, const RECT *r);
const WCHAR *ov_style_tip(int id);
void ov_style_ellipse(const OvAnno *a, const Surf *s);
bool ov_style_hit(const OvAnno *a, POINT p, int margin);
