/* Detector, recognizer and layout from sniplite 1.x (a3e91f9).
 * Preserve its integer interpolation, box thresholds, reading order and
 * overlapping bands. Pixels are BGRA8. Text stays UTF-8 throughout. */
#define DET_AREA 600000.0f  /* the detector is given about this many pixels when the screen's scaling allows */
#define DET_CAP 4000000.0f  /* and never more than this many */
#define DET_PAD 16          /* margin around the picture, so text at its edge is still found */
#define DET_THRESH 0.3f     /* a pixel is text above this */
#define BOX_THRESH 0.5f     /* a region is a line when its pixels average above this */
#define BOX_GROW 1.6f       /* the detector marks the core of a line: grow the box back */
#define REC_H 48
#define REC_MIN_W 320       /* the width the recognizer was trained at: narrower reads worse (measured) */
#define REC_WORKERS 8       /* at most this many threads read lines at once */
#define TEXT_SCORE 0.5f     /* a line is kept when its characters average above this */
#define MAX_BOXES 4000

typedef struct {
    int l, t, r, b; /* in the picture */
    float score;
    float cx, cy, ux, uy, ow, oh; /* slanted line (ow > 0): center, unit axis, oriented size */
} Box;

typedef struct {
    int x0, x1, y; /* x1 inclusive */
    int up;        /* a run of the same region nearer its first; itself for the first */
    int l, r, b;   /* the region's box, kept in its first run (its top is that run's y) */
    double area, sx, sy, sxx, sxy, syy; /* moments for slanted lines, kept in the first run */
} Run;

/* Evaluate an elongated slanted region via 2x2 PCA moments. Returns:
 *  1 = accepted slanted box written to *b
 * -1 = slanted region rejected (score/size too low)
 *  0 = upright/vertical region (use the axis-aligned fast path) */
static int det_try_slanted(const Run *q, const float *p, int W, float inv, int w, int h, Box *b)
{
    double inva = 1.0 / q->area, mx = q->sx * inva, my = q->sy * inva;
    double cxx = q->sxx * inva - mx * mx, cyy = q->syy * inva - my * my, cxy = q->sxy * inva - mx * my;
    double diff = cxx - cyy, disc = sqrt(diff * diff + 4.0 * cxy * cxy);
    double lam1 = 0.5 * (cxx + cyy + disc), lam2 = 0.5 * (cxx + cyy - disc);
    double vx = diff >= 0.0 ? lam1 - cyy : cxy, vy = diff >= 0.0 ? cxy : lam1 - cxx;
    double vlen = sqrt(vx * vx + vy * vy);
    if (vlen <= 1e-6 || lam1 <= 4.0 * (lam2 > 0.25 ? lam2 : 0.25))
        return 0;
    float ux = (float)(vx / vlen), uy = (float)(vy / vlen);
    if (ux < 0.0f) { ux = -ux; uy = -uy; }
    float auy = uy < 0.0f ? -uy : uy;
    if (auy <= 0.05f || ux <= 0.5f)
        return 0;
    int x0 = q->l, x1 = q->r, y0 = q->y, y1 = q->b;
    float fmx = (float)mx, fmy = (float)my;
    float umin = 1e9f, umax = -1e9f, vmin = 1e9f, vmax = -1e9f, osum = 0.0f;
    int ocnt = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = y0; y <= y1; y++) {
            const float *row = p + (size_t)y * W;
            float dy = (float)y - fmy;
            for (int x = x0; x <= x1; x++) {
                float dx = (float)x - fmx;
                float pu = dx * ux + dy * uy, pv = -dx * uy + dy * ux;
                if (!pass) {
                    if (row[x] <= DET_THRESH) continue;
                    if (pu < umin) umin = pu;
                    if (pu > umax) umax = pu;
                    if (pv < vmin) vmin = pv;
                    if (pv > vmax) vmax = pv;
                } else if (pu >= umin && pu <= umax && pv >= vmin && pv <= vmax) {
                    osum += row[x];
                    ocnt++;
                }
            }
        }
        if (!pass && (umax - umin <= (vmax - vmin) * 1.3f || vmax - vmin < 2.0f))
            return 0;
    }
    float ow = umax - umin, oh = vmax - vmin;
    float oscore = ocnt ? osum / (float)ocnt : 0.0f;
    float grow = ow * oh * BOX_GROW / (2.0f * (ow + oh));
    if (oscore < BOX_THRESH || oh + 2.0f * grow < 5.0f)
        return -1;
    float uc = 0.5f * (umin + umax), vc = 0.5f * (vmin + vmax);
    float cx = (fmx + uc * ux - vc * uy - DET_PAD) * inv;
    float cy = (fmy + uc * uy + vc * ux - DET_PAD) * inv;
    float fw = (ow + 2.0f * grow) * inv, fh = (oh + 2.0f * grow) * inv;
    if (fw <= 3.0f || fh <= 3.0f)
        return -1;
    float hx = 0.5f * (fw * ux + fh * auy), hy = 0.5f * (fw * auy + fh * ux);
    b->l = CLAMPI((int)(cx - hx + 0.5f), 0, w - 1);
    b->t = CLAMPI((int)(cy - hy + 0.5f), 0, h - 1);
    b->r = CLAMPI((int)(cx + hx + 0.5f), 0, w - 1);
    b->b = CLAMPI((int)(cy + hy + 0.5f), 0, h - 1);
    b->score = oscore;
    b->cx = cx; b->cy = cy; b->ux = ux; b->uy = uy; b->ow = fw; b->oh = fh;
    return 1;
}

/* The first interpolation truncates. Only the second rounds to nearest. */
typedef struct { float b, g, r; } Color;

static inline Color sample(uint32_t p00, uint32_t p01, uint32_t p10, uint32_t p11, int wx, int wy)
{
    float v[3];
    for (int i = 0; i < 3; i++) {
        unsigned shift = 8 * i;
        int top = (((p00 >> shift) & 255) * (256 - wx) + ((p01 >> shift) & 255) * wx) >> 8;
        int bot = (((p10 >> shift) & 255) * (256 - wx) + ((p11 >> shift) & 255) * wx) >> 8;
        int channel = (top * (256 - wy) + bot * wy + 128) >> 8;
        v[i] = channel * (1.0f / 127.5f) - 1.0f;
    }
    return (Color){v[0], v[1], v[2]};
}

static inline void put3(Color color, float *b, float *g, float *r)
{
    *b = color.b;
    *g = color.g;
    *r = color.r;
}

static void row_planes(const uint32_t *restrict px, int n, float *restrict b, float *restrict g, float *restrict r)
{
    for (int x = 0; x < n; x++) {
        uint32_t p = px[x];
        b[x] = (float)(p & 255) * (1.0f / 127.5f) - 1.0f;
        g[x] = (float)((p >> 8) & 255) * (1.0f / 127.5f) - 1.0f;
        r[x] = (float)((p >> 16) & 255) * (1.0f / 127.5f) - 1.0f;
    }
}

static inline uint64_t text_mask(const float *p)
{
#if defined(__aarch64__)
    const uint32x4_t bits = {1, 2, 4, 8};
    return vaddvq_u32(vandq_u32(vcgtq_f32(vld1q_f32(p), vdupq_n_f32(DET_THRESH)), bits));
#else
    unsigned mask = 0;
    for (int i = 0; i < 4; i++) mask |= (p[i] > DET_THRESH) << i;
    return mask;
#endif
}

/* where source pixels fall for each of n output pixels of a resize from sn: the left
 * neighbour and the weight (0..256) of the right one, as OpenCV's linear resize */
static void resize_map(int n, int sn, int *at, int *weight)
{
    float step = (float)sn / (float)n;
    for (int i = 0; i < n; i++) {
        float s = ((float)i + 0.5f) * step - 0.5f;
        if (s < 0)
            s = 0;
        at[i] = MINI((int)s, sn - 1);
        weight[i] = at[i] + 1 < sn ? (int)((s - (float)(int)s) * 256.0f) : 0;
    }
}

/* ---- finding the lines ---- */

typedef struct {
    float *t;    /* 3 planes (blue, green, red) of W x H */
    int W, H;    /* multiples of 32 */
    int sw, sh;  /* the picture inside, after scaling, at (DET_PAD, DET_PAD) */
    float scale; /* <= 1 */
} DetIn;

/* How much smaller the detector may see the picture. It finds text down to about 9
 * pixels high (measured), and what is 12 pixels on a 100% screen is 24 on a 200% one:
 * so a big picture is shrunk towards DET_AREA, but never below its 100% size. */
static float det_scale(int w, int h, float screen)
{
    float area = (float)w * (float)h, s = 1, least = screen > 1 ? 1 / screen : 1;
    if (area > DET_AREA)
        s = sqrtf(DET_AREA / area);
    if (s < least)
        s = least;
    if (area * s * s > DET_CAP)
        s = sqrtf(DET_CAP / area);
    return s;
}

static bool det_input(const uint32_t *px, int stride, int w, int h, float scale, DetIn *d)
{
    size_t plane;
    /* A very narrow strip can gain several times its original area from margins
     * and alignment. Bound the actual model input before allocating the planes. */
    for (;;) {
        d->sw = scale < 1 ? MAXI(1, (int)((float)w * scale + 0.5f)) : w;
        d->sh = scale < 1 ? MAXI(1, (int)((float)h * scale + 0.5f)) : h;
        d->W = (d->sw + 2 * DET_PAD + 31) & ~31;
        d->H = (d->sh + 2 * DET_PAD + 31) & ~31;
        plane = (size_t)d->W * d->H;
        if (plane <= (size_t)DET_CAP)
            break;
        float shrink = sqrtf(DET_CAP / (float)plane);
        scale *= MINI(shrink, 0.99f);
    }
    d->scale = scale;
    d->t = malloc(plane * 3 * sizeof(float));
    int *xi = scale < 1 ? malloc((size_t)d->sw * sizeof(int) * 2) : NULL;
    if (!d->t || (scale < 1 && !xi)) {
        free(d->t);
        free(xi);
        return fail("out of memory");
    }
    int *xw = xi ? xi + d->sw : NULL;
    if (xi)
        resize_map(d->sw, w, xi, xw);
    float step = (float)h / (float)d->sh;
    for (int y = 0; y < d->sh; y++) {
        float *b = d->t + (size_t)(y + DET_PAD) * d->W + DET_PAD, *g = b + plane, *r = g + plane;
        if (xi) {
            float s = ((float)y + 0.5f) * step - 0.5f;
            if (s < 0)
                s = 0;
            int y0 = MINI((int)s, h - 1), wy = y0 + 1 < h ? (int)((s - (float)(int)s) * 256.0f) : 0;
            const uint32_t *a = px + (size_t)y0 * stride, *c = px + (size_t)MINI(y0 + 1, h - 1) * stride;
            for (int x = 0; x < d->sw; x++) {
                int x0 = xi[x], x1 = MINI(x0 + 1, w - 1);
                put3(sample(a[x0], a[x1], c[x0], c[x1], xw[x], wy), b + x, g + x, r + x);
            }
        } else {
            row_planes(px + (size_t)y * stride, w, b, g, r);
        }
        /* the margin left and right repeats the first and the last pixel */
        for (int c = 0; c < 3; c++) {
            float *p = b + plane * c;
            for (int x = -DET_PAD; x < 0; x++)
                p[x] = p[0];
            for (int x = d->sw; x < d->W - DET_PAD; x++)
                p[x] = p[d->sw - 1];
        }
    }
    /* and above and below, the first and the last row */
    for (int c = 0; c < 3; c++) {
        float *p = d->t + plane * c;
        for (int y = 0; y < DET_PAD; y++)
            memcpy(p + (size_t)y * d->W, p + (size_t)DET_PAD * d->W, (size_t)d->W * sizeof(float));
        for (int y = DET_PAD + d->sh; y < d->H; y++)
            memcpy(p + (size_t)y * d->W, p + (size_t)(DET_PAD + d->sh - 1) * d->W, (size_t)d->W * sizeof(float));
    }
    free(xi);
    return true;
}

static int run_first(Run *run, int i)
{
    while (run[i].up != i) {
        run[i].up = run[run[i].up].up; /* halve the path on the way */
        i = run[i].up;
    }
    return i;
}

/* The detector's map to boxes in the picture: the connected regions of text pixels,
 * each kept when it is big and sure enough, and grown by BOX_GROW.
 *
 * The map becomes one bit per pixel (4 pixels a comparison), each text pixel is
 * widened by one to the right and down as PaddleOCR does (two shifts and an OR), and
 * the rows are walked as runs of set bits found by bit scans: the cost is that of
 * reading the map once, plus a little per run. */
static int det_boxes(const float *p, const DetIn *d, int w, int h, Box *out)
{
    int W = d->W, H = d->H, nw = W / 64 + 1, n = 0;
    uint64_t *bits = calloc(1, (size_t)nw * 3 * sizeof(uint64_t)); /* this row, the one above, both widened */
    int cap = 4096, nrun = 0, above = 0, above_end = 0;
    Run *run = malloc((size_t)cap * sizeof(Run));
    if (!bits || !run)
        goto oom;
    uint64_t *cur = bits, *prev = bits + nw, *wide = bits + 2 * nw;
    for (int y = 0; y < H; y++) {
        const float *row = p + (size_t)y * W;
        for (int x = 0, k = 0; x < W; x += 64, k++) {
            uint64_t v = 0;
            for (int i = 0; i < 64 && x + i < W; i += 4)
                v |= text_mask(row + x + i) << i;
            cur[k] = v;
        }
        uint64_t carry = 0, any = 0;
        for (int k = 0; k < nw; k++) {
            uint64_t v = cur[k] | prev[k];
            wide[k] = v | v << 1 | carry;
            carry = v >> 63;
            any |= wide[k];
        }
        wide[nw - 1] &= ((uint64_t)1 << (W & 63)) - 1; /* nothing is widened past the right edge */
        int first = nrun;
        if (any) {
            /* a run starts at a set bit whose left neighbour is clear, and ends at one
             * whose right neighbour is clear: as many starts as ends, in the same order */
            uint64_t left = 0;
            for (int k = 0; k < nw; k++) {
                uint64_t v = wide[k], starts = v & ~(v << 1 | left);
                left = v >> 63;
                for (; starts; starts &= starts - 1) {
                    if (nrun == cap) {
                        Run *more = realloc(run, (size_t)(cap *= 2) * sizeof(Run));
                        if (!more)
                            goto oom;
                        run = more;
                    }
                    Run *q = &run[nrun];
                    q->x0 = k * 64 + __builtin_ctzll(starts);
                    q->y = y;
                    q->up = nrun++;
                }
            }
            int at = first;
            for (int k = 0; k < nw; k++) {
                uint64_t v = wide[k], right = k + 1 < nw ? wide[k + 1] << 63 : 0, ends = v & ~(v >> 1 | right);
                for (; ends; ends &= ends - 1) {
                    Run *q = &run[at++];
                    q->x1 = k * 64 + __builtin_ctzll(ends);
                    q->l = q->x0, q->r = q->x1, q->b = y;
                    double a = q->x0, e = q->x1, len = e - a + 1.0, yy = y;
                    q->area = len;
                    q->sx = len * (a + e) * 0.5;
                    q->sy = len * yy;
                    q->sxx = (e * (e + 1.0) * (2.0 * e + 1.0) - (a - 1.0) * a * (2.0 * a - 1.0)) * (1.0 / 6.0);
                    q->sxy = q->sx * yy;
                    q->syy = len * yy * yy;
                }
            }
            /* join with the runs of the row above that touch, corners included */
            for (int i = above, j = first; i < above_end && j < nrun;) {
                if (run[j].x0 <= run[i].x1 + 1 && run[i].x0 <= run[j].x1 + 1) {
                    int a = run_first(run, i), b = run_first(run, j);
                    if (a != b) {
                        int keep = MINI(a, b), gone = MAXI(a, b);
                        run[gone].up = keep;
                        run[keep].l = MINI(run[keep].l, run[gone].l);
                        run[keep].r = MAXI(run[keep].r, run[gone].r);
                        run[keep].b = MAXI(run[keep].b, run[gone].b);
                        run[keep].area += run[gone].area;
                        run[keep].sx += run[gone].sx;
                        run[keep].sy += run[gone].sy;
                        run[keep].sxx += run[gone].sxx;
                        run[keep].sxy += run[gone].sxy;
                        run[keep].syy += run[gone].syy;
                    }
                }
                run[i].x1 < run[j].x1 ? i++ : j++;
            }
        }
        above = first, above_end = nrun;
        uint64_t *swap = cur;
        cur = prev, prev = swap;
    }
    float inv = 1.0f / d->scale;
    for (int i = 0; i < nrun && n < MAX_BOXES; i++) {
        const Run *q = &run[i];
        if (q->up != i)
            continue;
        int x0 = q->l, x1 = q->r, y0 = q->y, y1 = q->b;
        int bw = x1 - x0, bh = y1 - y0; /* as PaddleOCR measures: between the centres of the edge pixels */
        if (MINI(bw, bh) < 3)
            continue;
        int sl = det_try_slanted(q, p, W, inv, w, h, &out[n]);
        if (sl) {
            if (sl > 0) n++;
            continue;
        }
        float part[4] = {0};
        float sum = 0;
        for (int y = y0; y <= y1; y++) {
            const float *row = p + (size_t)y * W;
            int x = x0;
            for (; x + 4 <= x1 + 1; x += 4)
                for (int k = 0; k < 4; k++) part[k] += row[x + k];
            for (; x <= x1; x++)
                sum += row[x];
        }
        float score = (sum + part[0] + part[1] + part[2] + part[3]) / (float)((bw + 1) * (bh + 1));
        if (score < BOX_THRESH)
            continue;
        float grow = (float)bw * (float)bh * BOX_GROW / (2.0f * (float)(bw + bh));
        if ((float)MINI(bw, bh) + 2 * grow < 5)
            continue;
        /* back to the picture: off with the margin, undo the scaling */
        Box *b = &out[n];
        b->l = CLAMPI((int)(((float)x0 - grow - DET_PAD) * inv + 0.5f), 0, w - 1);
        b->t = CLAMPI((int)(((float)y0 - grow - DET_PAD) * inv + 0.5f), 0, h - 1);
        b->r = CLAMPI((int)(((float)x1 + grow - DET_PAD) * inv + 0.5f), 0, w - 1);
        b->b = CLAMPI((int)(((float)y1 + grow - DET_PAD) * inv + 0.5f), 0, h - 1);
        b->score = score;
        b->ow = 0.0f;
        if (b->r - b->l > 3 && b->b - b->t > 3)
            n++;
    }
    free(bits);
    free(run);
    return n;
oom:
    free(bits);
    free(run);
    fail("out of memory");
    return -1;
}

static bool run(const Net *net, float *data, const int64_t *shape, OrtValue **out, float **values, int64_t *dims, int ndims)
{
    size_t bytes = sizeof(float);
    for (int i = 0; i < 4; i++)
        bytes *= (size_t)shape[i];
    OrtValue *in = NULL;
    OrtTensorTypeAndShapeInfo *sh = NULL;
    *out = NULL;
    const char *in_names[1] = {net->in}, *out_names[1] = {net->out};
    bool good = ok(ort->CreateTensorWithDataAsOrtValue(G.mem, data, bytes, shape, 4, ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in)) &&
                ok(ort->Run(net->s, NULL, in_names, (const OrtValue *const *)&in, 1, out_names, 1, out)) &&
                ok(ort->GetTensorMutableData(*out, (void **)values)) && ok(ort->GetTensorTypeAndShape(*out, &sh));
    size_t nd = 0;
    if (good)
        good = ok(ort->GetDimensionsCount(sh, &nd)) && ((int)nd == ndims || fail("a model answered in an unexpected shape")) &&
               ok(ort->GetDimensions(sh, dims, nd));
    if (sh)
        ort->ReleaseTensorTypeAndShapeInfo(sh);
    if (in)
        ort->ReleaseValue(in);
    if (!good && *out) {
        ort->ReleaseValue(*out);
        *out = NULL;
    }
    return good;
}

/* ---- reading the lines ---- */

/* Index and value of the largest of n numbers. When they are probabilities (they add
 * up to 1), nothing can beat one above a half, so the search stops there: for the
 * blank, which is most steps, at the first number. */
static int argmax(const float *v, int n, bool probabilities, float *best)
{
    int at = 0;
    float b = v[0], enough = probabilities ? 0.5f : 3.0e38f;
    for (int i = 1; i < n && b <= enough; i++)
        if (v[i] > b) {
            b = v[i];
            at = i;
        }
    *best = b;
    return at;
}

/* what one reading thread keeps between lines, so nothing is allocated per line */
typedef struct {
    float *t;     /* the recognizer's input */
    size_t tcap;  /* in floats */
    int *map;     /* resize_map's two arrays */
    int mapcap;
    Str chars;    /* the text of the lines this thread read */
} Scratch;

/* One line of the picture as the recognizer's input: its box scaled to REC_H high and
 * rw wide into 3 planes of row length W, the rest of each row zero (the padding the
 * model was trained with). A box much taller than wide is vertical text and is
 * turned on its side first, as PaddleOCR does. */
static void rec_fill(const uint32_t *px, int stride, const Box *bx, bool turn, float *t, int W, int rw, int *xi)
{
    int cw = bx->r - bx->l, ch = bx->b - bx->t;
    int sw = turn ? ch : cw, sh = turn ? cw : ch; /* the source as the recognizer sees it */
    int *xw = xi + rw;
    resize_map(rw, sw, xi, xw);
    size_t plane = (size_t)W * REC_H;
    float step = (float)sh / (float)REC_H;
    const uint32_t *o = px + (size_t)bx->t * stride + bx->l;
    for (int y = 0; y < REC_H; y++) {
        float s = ((float)y + 0.5f) * step - 0.5f;
        if (s < 0)
            s = 0;
        int y0 = MINI((int)s, sh - 1), y1 = MINI(y0 + 1, sh - 1), wy = y0 + 1 < sh ? (int)((s - (float)(int)s) * 256.0f) : 0;
        float *b = t + (size_t)y * W, *g = b + plane, *r = g + plane;
        if (!turn) {
            const uint32_t *a = o + (size_t)y0 * stride, *c = o + (size_t)y1 * stride;
            for (int x = 0; x < rw; x++) {
                int x0 = xi[x], x1 = MINI(x0 + 1, sw - 1);
                put3(sample(a[x0], a[x1], c[x0], c[x1], xw[x], wy), b + x, g + x, r + x);
            }
        } else { /* turned a quarter left: (x, y) of the turned line is (cw - 1 - y, x) of the box */
            const uint32_t *a = o + (cw - 1 - y0), *c = o + (cw - 1 - y1);
            for (int x = 0; x < rw; x++) {
                size_t r0 = (size_t)xi[x] * stride, r1 = (size_t)MINI(xi[x] + 1, sw - 1) * stride;
                put3(sample(a[r0], a[r1], c[r0], c[r1], xw[x], wy), b + x, g + x, r + x);
            }
        }
        if (rw < W) {
            memset(b + rw, 0, (size_t)(W - rw) * sizeof(float));
            memset(g + rw, 0, (size_t)(W - rw) * sizeof(float));
            memset(r + rw, 0, (size_t)(W - rw) * sizeof(float));
        }
    }
}

/* The recognizer's answer for one line (T steps of C probabilities) as text: the best
 * character of every step, without repeats and blanks. The score is the mean
 * probability of the characters kept, 0 when there are none. */
static bool decode(const float *p, int T, int C, Str *s, float *score)
{
    int last = 0, kept = 0;
    float sum = 0, one = 0;
    for (int i = 0; i < C; i++)
        one += p[i];
    bool probabilities = one > 0.99f && one < 1.01f;
    for (int t = 0; t < T; t++, p += C) {
        float best;
        int at = argmax(p, C, probabilities, &best);
        if (at && at != last) { /* 0 is the blank */
            bool added = at <= G.ndict
                             ? append(s, G.dict + G.dict_at[at - 1], G.dict_at[at] - G.dict_at[at - 1] - 1)
                             : append(s, " ", 1); /* the entry after the list is the space */
            if (!added)
                return fail("out of memory");
            sum += best;
            kept++;
        }
        last = at;
    }
    *score = kept ? sum / (float)kept : 0;
    return true;
}

static void rec_fill_rot(const uint32_t *px, int stride, int img_w, int img_h, const Box *bx, float *t, int W, int rw)
{
    size_t plane = (size_t)W * REC_H;
    float ux = bx->ux, uy = bx->uy, vx = -uy, vy = ux;
    float sx_step = bx->ow / (float)rw, sy_step = bx->oh / (float)REC_H;
    float ox = bx->cx - 0.5f * bx->ow * ux - 0.5f * bx->oh * vx;
    float oy = bx->cy - 0.5f * bx->ow * uy - 0.5f * bx->oh * vy;
    for (int y = 0; y < REC_H; y++) {
        float lv = ((float)y + 0.5f) * sy_step;
        float rx = ox + lv * vx + 0.5f * sx_step * ux;
        float ry = oy + lv * vy + 0.5f * sx_step * uy;
        float *b = t + (size_t)y * W, *g = b + plane, *r = g + plane;
        for (int x = 0; x < rw; x++, rx += sx_step * ux, ry += sx_step * uy) {
            int ix = (int)rx - ((int)rx > rx), iy = (int)ry - ((int)ry > ry);
            int wx = (int)((rx - (float)ix) * 256.0f), wy = (int)((ry - (float)iy) * 256.0f);
            int x0 = CLAMPI(ix, 0, img_w - 1), x1 = CLAMPI(ix + 1, 0, img_w - 1);
            int y0 = CLAMPI(iy, 0, img_h - 1), y1 = CLAMPI(iy + 1, 0, img_h - 1);
            const uint32_t *r0 = px + (size_t)y0 * stride, *r1 = px + (size_t)y1 * stride;
            put3(sample(r0[x0], r0[x1], r1[x0], r1[x1], wx, wy), b + x, g + x, r + x);
        }
        if (rw < W) {
            memset(b + rw, 0, (size_t)(W - rw) * sizeof(float));
            memset(g + rw, 0, (size_t)(W - rw) * sizeof(float));
            memset(r + rw, 0, (size_t)(W - rw) * sizeof(float));
        }
    }
}

/* The lines are read by several threads at once, each taking the next line off a
 * shared counter and running the recognizer for it itself. */
typedef struct {
    const uint32_t *px;
    int stride, img_w, img_h, nbox;
    const Box *box;
    OcrLine *slot; /* one per box; .row holds the reading thread until the texts are merged */
    Scratch scratch[REC_WORKERS];
    atomic_int next, worker;
    atomic_bool failed;
} Reading;

static bool read_one(Reading *j, int at, int who)
{
    const Box *b = &j->box[at];
    Scratch *sc = &j->scratch[who];
    int cw = b->r - b->l, ch = b->b - b->t;
    bool turn = b->ow <= 0.0f && ch * 2 >= cw * 3;
    float want = (float)REC_H * (b->ow > 0.0f ? b->ow / b->oh : turn ? (float)ch / (float)cw : (float)cw / (float)ch);
    if (!isfinite(want) || want > 65536.0f) return fail("text line too wide");
    int rw = MAXI(1, (int)want + ((float)(int)want < want)), W = MAXI(REC_MIN_W, rw);
    size_t need = (size_t)W * REC_H * 3;
    if (need > sc->tcap) {
        free(sc->t);
        sc->t = malloc((sc->tcap = need + need / 2) * sizeof(float));
    }
    if (rw * 2 > sc->mapcap) {
        free(sc->map);
        sc->map = malloc((size_t)(sc->mapcap = rw * 3) * sizeof(int));
    }
    if (!sc->t || !sc->map) {
        sc->tcap = 0, sc->mapcap = 0;
        return fail("out of memory");
    }
    if (b->ow > 0.0f)
        rec_fill_rot(j->px, j->stride, j->img_w, j->img_h, b, sc->t, W, rw);
    else
        rec_fill(j->px, j->stride, b, turn, sc->t, W, rw, sc->map);
    OrtValue *res = NULL;
    float *p = NULL;
    int64_t shape[4] = {1, 3, REC_H, W}, dims[3];
    if (!run(&G.rec, sc->t, shape, &res, &p, dims, 3))
        return false;
    OcrLine *ln = &j->slot[at];
    if (dims[0] != 1 || dims[1] <= 0 || dims[1] > INT_MAX || dims[2] <= 0 || dims[2] > INT_MAX) {
        ort->ReleaseValue(res);
        return fail("the recognition model answered in an unexpected size");
    }
    int steps = (int)MINI(dims[1], (int64_t)rw * dims[1] / W + 2); /* the rest is padding */
    ln->text = sc->chars.n;
    bool good = decode(p, steps, (int)dims[2], &sc->chars, &ln->score);
    ort->ReleaseValue(res);
    if (!good)
        return false;
    ln->len = sc->chars.n - ln->text;
    ln->row = who;
    ln->rc = (Rect){b->l, b->t, b->r, b->b};
    return true;
}

static void *read_thread(void *arg)
{
    Reading *j = arg;
    int who = atomic_fetch_add_explicit(&j->worker, 1, memory_order_relaxed);
    while (!atomic_load_explicit(&j->failed, memory_order_relaxed)) {
        int at = atomic_fetch_add_explicit(&j->next, 1, memory_order_relaxed);
        if (at >= j->nbox) break;
        if (!read_one(j, at, who)) atomic_store(&j->failed, true);
    }
    return NULL;
}

static bool read_lines(const uint32_t *px, int stride, int w, int h, const Box *box, int nbox, OcrOut *out)
{
    Reading *j = calloc(1, sizeof *j);
    out->line = calloc(1, (size_t)nbox * sizeof(OcrLine));
    if (j)
        j->slot = calloc(1, (size_t)nbox * sizeof(OcrLine));
    if (!j || !j->slot || !out->line) {
        if (j)
            free(j->slot);
        free(j);
        return fail("out of memory");
    }
    j->px = px, j->stride = stride, j->img_w = w, j->img_h = h, j->nbox = nbox, j->box = box;
    pthread_t th[REC_WORKERS];
    atomic_init(&j->next, 0);
    atomic_init(&j->worker, 0);
    atomic_init(&j->failed, false);
    int nth = 0, want = MINI(G.workers, nbox) - 1;
    while (nth < want && pthread_create(&th[nth], NULL, read_thread, j) == 0) nth++;
    read_thread(j);
    for (int i = 0; i < nth; i++) pthread_join(th[i], NULL);
    bool good = !j->failed;
    for (int i = 0; i < nbox && good; i++) { /* the lines that are sure enough, into one text */
        const OcrLine *ln = &j->slot[i];
        if (ln->score < TEXT_SCORE || !ln->len)
            continue;
        OcrLine *o = &out->line[out->n++];
        *o = *ln;
        o->text = out->chars.n;
        if (!append(&out->chars, j->scratch[ln->row].chars.p + ln->text, ln->len))
            good = fail("out of memory");
    }
    for (int i = 0; i < REC_WORKERS; i++) {
        free(j->scratch[i].t);
        free(j->scratch[i].map);
        free(j->scratch[i].chars.p);
    }
    free(j->slot);
    free(j);
    return good;
}

/* insertion sort of indices: stable, and the lists are short or nearly sorted */
static void sort_by(int *idx, int n, const float *key)
{
    for (int i = 1; i < n; i++) {
        int v = idx[i], j = i;
        for (; j > 0 && key[idx[j - 1]] > key[v]; j--)
            idx[j] = idx[j - 1];
        idx[j] = v;
    }
}

/* Reading order: top to bottom; lines that overlap by half their height are one row
 * and go left to right. Without the memory for it, false and the lines freed: their
 * rows would still be the reading threads'. */
static bool arrange(OcrOut *o)
{
    int n = o->n;
    if (n < 2) {
        if (n)
            o->line[0].row = 0;
        return true;
    }
    OcrLine *sorted = calloc(1, (size_t)n * (sizeof(OcrLine) + sizeof(int) + sizeof(float)));
    if (sorted) {
        int *idx = (int *)(sorted + n);
        float *key = (float *)(idx + n);
        for (int i = 0; i < n; i++) {
            idx[i] = i;
            key[i] = (float)(o->line[i].rc.top + o->line[i].rc.bottom);
        }
        sort_by(idx, n, key);
        int row = 0;
        for (int i = 0; i < n;) {
            const Rect *a = &o->line[idx[i]].rc;
            int top = a->top, bottom = a->bottom, j = i + 1;
            for (; j < n; j++) {
                const Rect *b = &o->line[idx[j]].rc;
                int over = MINI(bottom, b->bottom) - MAXI(top, b->top);
                if (over * 2 < MINI(bottom - top, b->bottom - b->top))
                    break;
            }
            for (int k = i; k < j; k++)
                key[idx[k]] = (float)o->line[idx[k]].rc.left;
            sort_by(idx + i, j - i, key);
            for (int k = i; k < j; k++) {
                sorted[k] = o->line[idx[k]];
                sorted[k].row = row;
            }
            row++;
            i = j;
        }
        memcpy(o->line, sorted, (size_t)n * sizeof(OcrLine));
        free(sorted);
        return true;
    }
    ocr_free(o);
    return fail("out of memory");
}

/* one picture, looked at as a whole; its lines as they were found, not yet in reading order */
static bool run_band(const uint32_t *px, int stride, int w, int h, float screen, OcrOut *out)
{
    memset(out, 0, sizeof *out);
    DetIn d;
    if (!det_input(px, stride, w, h, det_scale(w, h, screen), &d))
        return false;
    OrtValue *res = NULL;
    float *p = NULL;
    int64_t shape[4] = {1, 3, d.H, d.W}, dims[4];
    Box *box = malloc((size_t)MAX_BOXES * sizeof(Box));
    bool good = box ? run(&G.det, d.t, shape, &res, &p, dims, 4) : fail("out of memory");
    if (good && (dims[0] != 1 || dims[1] != 1 || dims[2] != d.H || dims[3] != d.W))
        good = fail("the detection model answered in an unexpected size");
    int nbox = good ? det_boxes(p, &d, w, h, box) : -1;
    if (res)
        ort->ReleaseValue(res);
    free(d.t);
    good = nbox >= 0;
    if (nbox > 0)
        good = read_lines(px, stride, w, h, box, nbox, out);
    free(box);
    if (!good)
        ocr_free(out);
    return good;
}

/* A picture much taller than a screen (a long screenshot) would have to be shrunk until
 * its text is too small to find. It is read in bands instead, each about a screen's
 * worth of pixels and overlapping the next by BAND_LAP rows: a line near a seam is whole
 * in one of the two bands, and is taken from the band whose inner part holds its middle. */
#define BAND_AREA 1500000
#define BAND_LAP 160

static bool ocr_run(const uint32_t *px, int stride, int w, int h, float screen, OcrOut *out)
{
    if (!px || w <= 0 || h <= 0 || stride < w || (int64_t)w * h > (1 << 28)) {
        memset(out, 0, sizeof *out);
        return fail("invalid recognition image size");
    }
    if (w < 4 || h < 4) {
        memset(out, 0, sizeof *out);
        return true;
    }
    int band = CLAMPI(BAND_AREA / MAXI(w, 1), 512, 2400);
    if (h <= band + BAND_LAP)
        return run_band(px, stride, w, h, screen, out) && arrange(out);
    memset(out, 0, sizeof *out);
    int cap = 0;
    for (int y0 = 0;; y0 += band - BAND_LAP) {
        int y1 = MINI(y0 + band, h);
        bool last = y1 == h;
        OcrOut part;
        if (!run_band(px + (size_t)y0 * stride, stride, w, y1 - y0, screen, &part)) {
            ocr_free(out);
            return false;
        }
        int from = y0 ? y0 + BAND_LAP / 2 : 0, to = last ? h : y1 - BAND_LAP / 2; /* the rows this band answers for */
        for (int i = 0; i < part.n; i++) {
            OcrLine ln = part.line[i];
            int mid = y0 + (ln.rc.top + ln.rc.bottom) / 2;
            if (mid < from || mid >= to)
                continue;
            ln.rc.top += y0, ln.rc.bottom += y0;
            ln.text = out->chars.n;
            OcrLine *more = out->line;
            if (!append(&out->chars, part.chars.p + part.line[i].text, ln.len))
                more = NULL;
            else if (out->n == cap)
                more = realloc(out->line, (size_t)(cap = cap ? cap * 2 : 256) * sizeof(OcrLine));
            if (!more) {
                ocr_free(&part);
                ocr_free(out);
                return fail("out of memory");
            }
            out->line = more;
            out->line[out->n++] = ln;
        }
        ocr_free(&part);
        if (last)
            break;
    }
    return arrange(out);
}
