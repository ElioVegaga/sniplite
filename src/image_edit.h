#pragma once
#include "shot.h"

/* Reuse the capture editor over source pixels from a pin or a stitched image. */
extern uint8_t image_editing;
extern RECT image_edit_view;
bool image_edit_begin(const uint32_t *pixels, int w, int h, HWND pin, HMONITOR monitor);
bool image_edit_shot(Shot *shot);
void image_edit_pan(int direction, int horizontal);
void image_edit_done(int action, Img *visible);
void image_edit_cancel(void);
