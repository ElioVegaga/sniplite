/* Preferences-only motion. All coordinates are in the button's client area. */
#pragma once
#include "common.h"

enum { RIPPLE_MS = 320, PREF_WAVE_TIMER = 91 };
typedef struct { POINT point; double began; } Ripple;

static inline bool ripple_motion(void)
{
    BOOL animation = TRUE;
    HIGHCONTRASTW high = {sizeof high};
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animation, 0);
    SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof high, &high, 0);
    return animation && !(high.dwFlags & HCF_HIGHCONTRASTON);
}
void ripple_ellipse(HDC dc, RECT box, int inset, int corner, POINT p, int radius, COLORREF color);
