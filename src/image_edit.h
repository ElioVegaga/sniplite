#pragma once
#include "shot.h"

/* Reuse the capture editor over source pixels from a pin or a stitched image. */
extern uint8_t image_editing;
extern uint8_t image_edit_live;
extern uint8_t image_edit_topmost;
extern RECT image_edit_view;
bool image_edit_begin(const uint32_t *pixels, int w, int h, HWND pin, HMONITOR monitor);
bool image_edit_shot(Shot *shot);
bool image_edit_pan(int direction, int horizontal);
void image_edit_done(int action, Img *visible);
void image_edit_cancel(void);
void image_edit_sync_bars(int show);
void image_edit_after_show(void);
void image_edit_before_hide(void);
void image_edit_drag_begin(POINT p);
void image_edit_drag_move(void);
void image_edit_drag_cancel(void);
void image_edit_track_leave(void);
void image_edit_on_leave(void);
void image_edit_mon_rect(RECT *out, int x, int y);
float image_edit_scale(void);
HWND image_edit_pin(void);
void image_edit_pin_destroyed(HWND pin);
void image_edit_set_topmost(bool on);
