/* Random mosaic shares the number annotation's unused word. The pattern travels
 * with the annotation, including deep copies made for undo and redo. */
static uint32_t mosaic_next_seed(void)
{
    static uint32_t serial;
    if (!serial) {
        LARGE_INTEGER ticks = {0};
        QueryPerformanceCounter(&ticks);
        serial = ticks.LowPart ^ (uint32_t)ticks.HighPart ^ GetCurrentProcessId();
    }
    if (!++serial)
        ++serial;
    return serial;
}

uint32_t mosaic_new_seed(void)
{
    return sizes.random_mosaic ? mosaic_next_seed() : 0;
}

bool mosaic_is_random(void)
{
    BYTE *a = size_target();
    return a ? *(uint32_t *)(a + AN_MOSAIC_SEED) != 0 : sizes.random_mosaic;
}

void mosaic_toggle(void)
{
    if (prop_tool() != T_MOSAIC)
        return;
    bool enable = !mosaic_is_random();
    BYTE *a = size_target();
    if (a) {
        _Alignas(8) BYTE before[AN_BYTES];
        if (!anno_copy(before, a) || !op_push(OP_EDIT, ov_int(OV_PICK), before))
            return;
        *(uint32_t *)(a + AN_MOSAIC_SEED) = enable ? mosaic_next_seed() : 0;
        ++*(unsigned *)(O + OV_ACT_VER);
    }
    sizes.random_mosaic = enable;
}

/* No source surface is needed. Coordinates are relative to the annotation,
 * so repainting a clipped band gives exactly the corresponding exported pixels. */
void d_random_mosaic(const Surf *dst, const RECT *area, int block, uint32_t seed)
{
    RECT r = rect_isect(*area, dst->clip);
    if (rect_empty(&r))
        return;
    block = MAXI(block, 2);
    unsigned dx = (unsigned)r.left - (unsigned)area->left;
    unsigned dy = (unsigned)r.top - (unsigned)area->top;
    unsigned row = dy / block, first_col = dx / block;
    int height = block - (int)(dy % block), first_width = block - (int)(dx % block);
    for (int y = r.top; y < r.bottom; row++) {
        uint32_t *line = surf_at(dst, r.left, y);
        uint32_t *out = line;
        int remaining = r.right - r.left, width = first_width;
        for (unsigned col = first_col; remaining; col++) {
            /* Finalize a coordinate hash once per block. Write every channel,
             * including alpha, without blending with the pixels underneath. */
            uint32_t h = (row * 0x9e3779b9u + col * 0x85ebca6bu) * (2u * seed + 1u);
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            h *= 0x846ca68bu;
            /* The top-left cell cycles through all 128 tones, so consecutive
             * strokes are visibly distinct even if they fit inside one block. */
            uint32_t tone = ((h >> 25) + seed * 73u) & 127u;
            uint32_t pixel = 0xff000000u | ((64u + tone) * 0x010101u);
            width = MINI(width, remaining);
            remaining -= width;
            for (int n = 0; n < width; n++)
                *out++ = pixel;
            width = block;
        }
        height = MINI(height, r.bottom - y);
        for (int n = 1; n < height; n++)
            memcpy(line + (size_t)n * dst->stride, line, (size_t)(out - line) * sizeof *line);
        y += height;
        height = block;
    }
}
