#pragma once

#define SHOT_COLOR_SDR 0
#define SHOT_COLOR_GDI 1
#define SHOT_COLOR_HDR 2
#define SHOT_COLOR_HDR_ROTATED 3

#ifndef __ASSEMBLER__
#include "shot.h"
#include <d3d11.h>
#include <dxgi1_6.h>

int shot_output_mode(IDXGIOutput *out, const WCHAR *device);
/* Returns the display's SDR white level in units of 80 / 1000 nits, or zero on failure. */
UINT shot_hdr_duplicate(IDXGIOutput1 *out, ID3D11Device *device, const WCHAR *name, IDXGIOutputDuplication **dup);
bool shot_hdr_map(Tile *tile, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, UINT white, POINT origin, bool check_blank);
typedef struct HdrWgc HdrWgc;
HdrWgc *shot_wgc_open(HMONITOR mon, bool confirmed_hdr);
void shot_wgc_close(HdrWgc *capture);
bool shot_wgc_read(HdrWgc *capture, Img *img, const RECT *area, UINT first_wait, bool repeat_on_resize);
bool shot_wgc_snapshot(Img *img, const RECT *area);
UINT shot_active_hdr_white(const WCHAR *device, bool confirmed_hdr);
bool shot_has_hdr(const RECT *area);
UINT shot_sdr_white(const WCHAR *device);
bool shot_hdr_blank(const void *src, UINT pitch, int w, int h);
bool shot_gdi_read(Img *img, int x, int y, DWORD operation);
bool shot_grab_live(Img *img, int x, int y, DWORD operation);
/* A capture owns this table. Start with NULL and mem_free it when the display closes. */
typedef struct HdrTransfer HdrTransfer;
bool shot_scrgb_to_bgra(HdrTransfer **table, uint32_t *dst, int stride, const void *src,
                        UINT pitch, int w, int h, UINT white);
#endif
