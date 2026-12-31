// A tinted sRGB texel, display-encoded: linearTosRGB(sRGBToLinear(srgbTexel) * linearTint) without
// decoding the texel. One power law decodes and encodes, so pow(pow(t, g) * c, 1/g) = t * pow(c, 1/g).
// Only for a colour that nothing reads or changes while it is linear (no fog, lights or
// post-processing colour). Included only by the variants that call it: the others stay the
// programs they were.

#ifndef SRGB_TINT_GLSL
#define SRGB_TINT_GLSL

#include "includes/srgb.glsl"

vec4 tintToSRGB(vec4 srgbTexel, vec4 linearTint){
    return vec4(srgbTexel.rgb * linearTosRGB(linearTint.rgb), srgbTexel.a * linearTint.a);
}

#endif
