/* MinGW x64 lowering helpers for the small Windows build. */
#include <math.h>
#include <stdint.h>

/* Expand scRGB binary16 without requiring F16C. Keep the sign bit on
 * zeroes and preserve the payload of non-finite values. */
float __extendhfsf2(_Float16 value)
{
    union { _Float16 value; uint16_t bits; } half = { value };
    uint32_t magnitude = half.bits & 0x7fff;
    union { uint32_t bits; float value; } f;
    if (magnitude < 0x400)
        f.value = magnitude * 0x1p-24f;
    else
        f.bits = (magnitude << 13) + (magnitude >= 0x7c00 ? 0x70000000u : 0x38000000u);
    f.bits |= (uint32_t)(half.bits & 0x8000) << 16;
    return f.value;
}

void sincosf(float angle, float *s, float *c)
{
    *s = sinf(angle);
    *c = cosf(angle);
}
