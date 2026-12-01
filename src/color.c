/* See color.h. The signal is agreement across many scanlines, not colour
 * difference alone: text edges jump harder but only on a few lines, while a
 * real partition jumps a little on nearly every line. */
#include "color.h"

#define COLOR_MAXLINE 4096 /* screen width/height this prototype handles */

static int diff_rgb(uint32_t a, uint32_t b)
{
    int d = 0;
    d += (int)(a & 0xff) - (int)(b & 0xff);
    d += (int)((a >> 8) & 0xff) - (int)((b >> 8) & 0xff);
    d += (int)((a >> 16) & 0xff) - (int)((b >> 16) & 0xff);
    return d < 0 ? -d : d;
}

static int flat_side(void *ctx, ColorPixel pixel, int x, int y, int dx, int dy,
                     const RECT *clip)
{
    int sx = x + dx * COLOR_EDGE_PAD, sy = y + dy * COLOR_EDGE_PAD;
    if (sx < clip->left || sx >= clip->right || sy < clip->top || sy >= clip->bottom)
        return 0;
    uint32_t base = pixel(ctx, sx, sy);
    for (int k = 1; k <= COLOR_RUN; k++) {
        int px = sx + dx * k, py = sy + dy * k;
        if (px < clip->left || px >= clip->right || py < clip->top || py >= clip->bottom)
            return 0;
        uint32_t c = pixel(ctx, px, py);
        int dr = (int)(c & 0xff) - (int)(base & 0xff);
        int dg = (int)((c >> 8) & 0xff) - (int)((base >> 8) & 0xff);
        int db = (int)((c >> 16) & 0xff) - (int)((base >> 16) & 0xff);
        if (dr < 0) dr = -dr;
        if (dg < 0) dg = -dg;
        if (db < 0) db = -db;
        if (dr > COLOR_RUN_TOL || dg > COLOR_RUN_TOL || db > COLOR_RUN_TOL)
            return 0;
    }
    return 1;
}

/* Collect the border positions along one axis into `pos`, their vote counts into
 * `votes`. vertical=1: scan rows for jumps in x; vertical=0: scan columns for
 * jumps in y. `pos` is an absolute screen coordinate. */
static int scan_axis(void *ctx, ColorPixel pixel, const RECT *clip, bool vertical,
                     int step, int *pos, int *votes, int cap)
{
    int lo = vertical ? clip->left : clip->top;
    int hi = vertical ? clip->right : clip->bottom;
    int outer_lo = vertical ? clip->top : clip->left;
    int outer_hi = vertical ? clip->bottom : clip->right;
    int n = hi - lo;
    if (n > COLOR_MAXLINE) n = COLOR_MAXLINE;
    for (int i = 0; i < n; i++) votes[i] = 0;

    int lines = 0;
    for (int o = outer_lo; o < outer_hi; o += step) {
        lines++;
        uint32_t prev = vertical ? pixel(ctx, lo, o) : pixel(ctx, o, lo);
        for (int i = lo + 1; i < hi && i - lo < COLOR_MAXLINE; i++) {
            uint32_t c = vertical ? pixel(ctx, i, o) : pixel(ctx, o, i);
            int d = diff_rgb(prev, c);
            if (d >= COLOR_MIN_DIFF) {
                int x = vertical ? i - 1 : o;
                int y = vertical ? o : i - 1;
                int dx = vertical ? -1 : 0, dy = vertical ? 0 : -1;
                if (flat_side(ctx, pixel, x, y, dx, dy, clip) &&
                    flat_side(ctx, pixel, vertical ? i : o, vertical ? o : i, -dx, -dy, clip))
                    votes[i - lo]++;
            }
            prev = c;
        }
    }

    int need = lines * COLOR_COVER / 100;
    if (need < 1) need = 1;
    int found = 0;
    for (int i = 0; i < n && found < cap; i++) {
        if (votes[i] < need)
            continue;
        int p = lo + i;
        if (found && p - pos[found - 1] <= COLOR_MERGE) {
            pos[found - 1] = p; /* the right edge of a 1-2px transition */
            votes[found - 1] = votes[i];
            continue;
        }
        pos[found] = p;
        votes[found] = votes[i];
        found++;
    }
    return found;
}

int color_boxes(void *ctx, ColorPixel pixel, RECT clip, ColorBox *out, int cap, int step)
{
    if (step < 1) step = 1;
    int xv[COLOR_MAX], yv[COLOR_MAX], xvotes[COLOR_MAXLINE], yvotes[COLOR_MAXLINE];
    int nx = scan_axis(ctx, pixel, &clip, true, step, xv, xvotes, COLOR_MAX);
    int ny = scan_axis(ctx, pixel, &clip, false, step, yv, yvotes, COLOR_MAX);
    int used = 0;

    /* Vertical strips: between consecutive borders and the clip edges. */
    int left = clip.left;
    for (int i = 0; i < nx && used < cap; i++) {
        if (xv[i] > left) {
            out[used++] = (RECT){left, clip.top, xv[i], clip.bottom};
            left = xv[i];
        }
    }
    if (used < cap && left < clip.right)
        out[used++] = (RECT){left, clip.top, clip.right, clip.bottom};

    /* Horizontal strips, same idea. Kept after the vertical ones so callers
     * that only want the coarse split can stop early. */
    int top = clip.top;
    for (int i = 0; i < ny && used < cap; i++) {
        if (yv[i] > top) {
            out[used++] = (RECT){clip.left, top, clip.right, yv[i]};
            top = yv[i];
        }
    }
    if (used < cap && top < clip.bottom)
        out[used++] = (RECT){clip.left, top, clip.right, clip.bottom};
    return used;
}

int color_cells(void *ctx, ColorPixel pixel, RECT clip, ColorBox *out, int cap, int step)
{
    if (step < 1) step = 1;
    int xv[COLOR_MAX], yv[COLOR_MAX], xvotes[COLOR_MAXLINE], yvotes[COLOR_MAXLINE];
    int nx = scan_axis(ctx, pixel, &clip, true, step, xv, xvotes, COLOR_MAX);
    int ny = scan_axis(ctx, pixel, &clip, false, step, yv, yvotes, COLOR_MAX);
    int xs[COLOR_MAX + 2], ys[COLOR_MAX + 2], nx2 = 0, ny2 = 0;
    xs[nx2++] = clip.left;
    for (int i = 0; i < nx && nx2 < COLOR_MAX + 1; i++)
        if (xv[i] > xs[nx2 - 1] && xv[i] < clip.right)
            xs[nx2++] = xv[i];
    xs[nx2++] = clip.right;
    ys[ny2++] = clip.top;
    for (int i = 0; i < ny && ny2 < COLOR_MAX + 1; i++)
        if (yv[i] > ys[ny2 - 1] && yv[i] < clip.bottom)
            ys[ny2++] = yv[i];
    ys[ny2++] = clip.bottom;

    int used = 0;
    for (int xi = 0; xi + 1 < nx2 && used < cap; xi++)
        for (int yi = 0; yi + 1 < ny2 && used < cap; yi++)
            out[used++] = (RECT){xs[xi], ys[yi], xs[xi + 1], ys[yi + 1]};
    return used;
}
