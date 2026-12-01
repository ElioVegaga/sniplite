/* Color-only visual partitions: find straight borders from pixel colours alone.
 * No CRT, no new DLL -- integer arithmetic and a pixel callback the caller supplies. */
#pragma once
#include "common.h"

#define COLOR_MIN_DIFF 6      /* sum of |dR|+|dG|+|dB| across a border */
#define COLOR_RUN      12     /* flat pixels required on each side */
#define COLOR_RUN_TOL  4      /* tolerance inside a flat run */
#define COLOR_EDGE_PAD 2      /* anti-aliased transition pixels to skip */
#define COLOR_COVER    25     /* minimum percent of scanlines that must vote */
#define COLOR_MERGE    4      /* merge border candidates within this gap */
#define COLOR_MAX      16     /* maximum boxes returned */

typedef RECT ColorBox;

/* pixel(ctx,x,y) -> 0xAABBGGRR (0 outside monitors), in screen coordinates. */
typedef uint32_t (*ColorPixel)(void *ctx, int x, int y);

/* Split `clip` (screen coords) along straight colour borders. Returns the number
 * of boxes written to `out` (<= cap): vertical strips first, then horizontal
 * strips. `step` is the scanline stride (1 = every row, 4 = every 4th row). */
int color_boxes(void *ctx, ColorPixel pixel, RECT clip, ColorBox *out, int cap, int step);

/* The border grid as non-overlapping cells, so each cell is one candidate for
 * the capture's chain. Only cells containing the point are normally used. */
int color_cells(void *ctx, ColorPixel pixel, RECT clip, ColorBox *out, int cap, int step);
