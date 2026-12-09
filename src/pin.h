/* Pinned images: borderless topmost windows. */
#pragma once
#include "common.h"

bool pin_init(HINSTANCE inst, HWND daemon);
/* Takes ownership of img. at_cursor: center on the cursor and shrink to fit the monitor;
 * otherwise the top-left goes to (x, y) at 100%. */
bool pin_add(Img *img, int x, int y, bool at_cursor);
bool pin_try_add(Img *img, int x, int y, bool at_cursor); /* takes ownership on success */
bool pin_replace_image(HWND window, Img *img); /* on success, takes ownership and keeps window placement */
bool pin_bounds(HWND window, RECT *bounds); /* entire zoomed image in desktop coordinates */
void pin_restore(HWND window, HWND behind, int dx, int dy); /* unhide window after live edit and apply any drag offset */
void pin_also_save(int x, int y); /* right after pin_add pinned a capture at (x, y): also_save for its picture */
void pin_toggle_all(void);
void pin_top_all(bool on); /* when the default changes, update the pins already on screen */
bool pin_default_top_set(bool on); /* change and persist the default from the pin menu */
bool pin_any_visible(void);
void pin_close_all(void);
int pin_count(void);
