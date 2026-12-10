/* Rotated capture selection: oriented coordinate frame, snapping, rendering, and output. */
#pragma once
#include "common.h"
#include "draw.h"
#include "shot.h"

extern uint8_t ov_rotate_on;
extern uint8_t ov_rot_cache_static;
extern uint8_t ov_rot_cache_oriented;

void ov_rot_reset(void);
bool ov_rot_active(void);
bool ov_rot_show_arrow(void);
uint32_t ov_rot_ver(void);

bool ov_rot_has(POINT p);
int ov_rot_hit_edges(POINT p);
bool ov_rot_hit(POINT p);
HCURSOR ov_rot_cursor(void);
HCURSOR ov_rot_edge_cursor(int edges);

void ov_rot_drag_save(void);
void ov_rot_begin(POINT p);
bool ov_rot_update(POINT p);
void ov_rot_end(void);
void ov_rot_cancel(void);
bool ov_rot_move(POINT p);
bool ov_rot_resize(POINT p);
bool ov_rot_arrow(int dx, int dy, bool ctrl, bool shift);

void ov_rot_label_text(WCHAR *dst, int *out_w, int *out_h);
void ov_rot_place_label(RECT *out, int w, int h, const RECT *mon);
void ov_rot_draw_label(const Surf *s, const WCHAR *text);
bool ov_rot_label_has(POINT p);
void ov_rot_arrow_rect(RECT *out);
void ov_rot_draw_arrow(const Surf *s);
void ov_rot_compose_gdi(const Surf *s, const RECT *B);
void ov_rot_draw_frame(const Surf *s, bool handles);
void ov_rot_mask_band(const Surf *s, const RECT *B);

void ov_rot_dc_dim(void);
int ov_rot_dc_sync(int border_t, int hs, bool handles);
void ov_rot_update_cache(void);
void ov_rot_clip_annotation_damage(RECT *old_r, RECT *new_r, const RECT *live);
bool ov_rot_gdi_dirty(RECT *old_r, RECT *new_r, int ring);
bool ov_rot_dc_dirty(RECT *old_r, RECT *new_r);

int ov_rot_out_w(void);
int ov_rot_out_h(void);
void ov_rot_aabb(RECT *out);
bool ov_rot_output_image(Img *out);
bool ov_rot_copy_shot(const Shot *sh, uint32_t *dst, int w, int h);
