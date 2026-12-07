#pragma once

#define SHOT_COLOR_SDR 0
#define SHOT_COLOR_GDI 1
#define SHOT_COLOR_HDR 2

#ifndef __ASSEMBLER__
#include "shot.h"
#include <d3d11.h>
#include <dxgi1_6.h>

int shot_output_mode(IDXGIOutput *out, const WCHAR *device);
/* Returns the display's SDR white level in units of 80 / 1000 nits, or zero on failure. */
UINT shot_hdr_duplicate(IDXGIOutput1 *out, ID3D11Device *device, const WCHAR *name, IDXGIOutputDuplication **dup);
bool shot_hdr_map(Tile *tile, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, UINT white);
bool shot_scrgb_to_bgra(uint32_t *dst, int stride, const void *src, UINT pitch, int w, int h, UINT white);
#endif
