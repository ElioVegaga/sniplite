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
    union { int ntext, lens_x; }; /* lens_x stores the manually placed left edge plus one */
    union { int num, fill, lens_y; };
} OvAnno;

_Static_assert(sizeof(OvAnno) == AN_BYTES, "annotation layout");
_Static_assert(offsetof(OvAnno, pt) == AN_PT, "annotation points");
_Static_assert(offsetof(OvAnno, lens_x) == AN_NTEXT, "lens position");
_Static_assert(offsetof(OvAnno, fill) == AN_FILL, "annotation fill");

void ov_style_begin(OvAnno *a);
int ov_toolbar_stroke_style(int tool);
void ov_toolbar_stroke_icon(const Surf *s, int variant, float x, float y, float size, uint32_t ink);
int ov_stroke_choice(int tool);
bool ov_shape_or_brush_choose(int tool);
bool ov_stroke_choose(int choice);
void ov_stroke_preview(const Surf *s, int choice, const RECT *r, uint32_t ink);
void toolbar_remember_styles(void);
bool ov_style_command(int id);
void ov_style_sample(POINT p);
void ov_style_edit_swatch(int slot);
uint16_t ov_style_key(void);
bool ov_style_active(int id);
bool ov_style_button(const Surf *s, int id, const RECT *r);
void ov_styled_line(const Surf *s, float x0, float y0, float x1, float y1, float width, uint32_t ink, int style);
const WCHAR *ov_style_tip(int id);
void ov_style_bordered_rect(const OvAnno *a, const Surf *s, RECT r);
void ov_style_ellipse(const OvAnno *a, const Surf *s);
void ov_style_star(const OvAnno *a, const Surf *s);
bool ov_lens_cache_changed(void);
int ov_lens_limit(const OvAnno *a);
void ov_lens_move(OvAnno *a, const OvAnno *origin, POINT down, POINT current);
RECT ov_lens_bounds(const OvAnno *a);
bool ov_lens_hit(const OvAnno *a, POINT point, int margin);
void ov_lens_draw(const OvAnno *a, const Surf *dst, const Surf *src, int border);
bool ov_style_hit(const OvAnno *a, POINT p, int margin);
int ov_text_pad(int px, int style);
void ov_text_draw(const Surf *s, HDC dc, const WCHAR *text, int len, POINT pos, int px, uint32_t color, int style);
void ov_text_free(void);
