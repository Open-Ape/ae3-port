// One pixel, computed in the whole numbers of the GS. Compiled in several forms:
//   TEXTURED  0, 1: colours, 2: indices and a palette, 3: a finished texture that the card filters,
//             4: the same for most of a scene: smooth, modulated, filtered, S T Q with Q above 0, frames of 32 bits, and a
//                texture that needs no other clamping than the card's. Almost all pixels are drawn by this one.
//   TARGET    0, 1: needs the target's alpha, 2: needs its colour and blends by itself
//   TESTED    0, 1: may drop pixels
//   FACTOR    0, 1: gives the blending its factor in a second output
//   REPLACED  for 3 and 4: a picture of a mod in the place of the texture (replaced.hlsli)
// Whole numbers are floats without a fraction: up to 2^24 they are exact, and Intel's cards multiply them faster.
#include "constants.hlsli"
#include "draw.hlsli"

Texture2D<float4> colours : register(t0);
Texture2D<uint> indices : register(t1);
Texture2D<float4> palettes : register(t2);
Texture2D<float4> target_before : register(t3);

SamplerState filter : register(s0);

float4 whole(float4 colour) { return floor(colour * 255 + 0.5); }

// The place in the texture before wrapping. Without a filter it is cut off to a whole texel.
float2 place_of(float3 place) {
    float2 at;
    if (texel_coordinates == 2) at = floor(place.xy + texel_rounding) / 16;
    else if (texel_coordinates == 1) at = place.xy / 16;
    else at = place.xy / (abs(place.z) > 1e-8 ? place.z : 1);
    return at * texture_scale;
}

#if TEXTURED >= 3

// Which of the smaller pictures the GS takes here. In this game they are more than reductions: far away the colours are paler, a sky has clouds that it does
// not have nearby, and a screen shows its picture instead of its dots. So it is the GS's number also where the card draws more points and could show a larger one.
float level(float q) {
    if (last_level == 0) return 0;
    const float at = clamp(-log2(max(abs(q), 1e-30)) * level_slope + level_offset, 0, last_level);
    return whole_levels ? floor(at + 0.5) : at;
}

#endif
#if (TEXTURED && TEXTURED < 3) || (TEXTURED == 3 && defined(REPLACED))

// `scale`: so many points stand for one texel
int wrapped(int c, uint mode, int size, int low, int high, const int scale) {
    switch (mode) {
    case 0:
        if (scale == 1) return c & (size - 1);
        return c >= 0 ? int(uint(c) % uint(size * scale)) : size * scale - 1 - int(uint(-c - 1) % uint(size * scale));
    case 1: return clamp(c, 0, size * scale - 1);
    case 2: return min(max(c, low * scale), high * scale + scale - 1);
    default: {
        const int texel = scale == 1 ? c : int(floor(float(c) / scale));
        return ((texel & low) | high) * scale + (c - texel * scale);
    }
    }
}

#endif
#ifdef REPLACED
#include "replaced.hlsli"
#elif TEXTURED == 3

float4 sampled(float3 place) {
    float2 at = place_of(place);
    const float number = level(place.z);
    if (!filter_linear) at = trunc(at + float2(sign(at)) / 256) + 0.5; // the middle of a texel: nothing to filter
    at = clamp(at + origin, inside.xy, inside.zw);
    return whole(colours.SampleLevel(filter, at * to_unit, number));
}

#elif TEXTURED == 4

#ifdef SLANTED
// Far away on a slanted surface a pixel covers a row of texels. The usual shader shows one of them, so that thin lines on the ground break up and
// flicker. This one shows the mean of the row, out of the same smaller picture that the game's formula takes. Where a pixel covers no more than one
// texel, nothing changes.
float4 sampled(float3 place) {
    const float2 uv = place.xy / place.z;
    const float number = level(place.z);
    const float4 middle = colours.SampleLevel(filter, uv, number);
    // How many texels it is to the next pixels. Before the division by Q everything grows evenly on the screen, so this is also right in the last
    // pixel of a triangle.
    const float2 right = (ddx(place.xy) - uv * ddx(place.z)) / (place.z * to_unit), down = (ddy(place.xy) - uv * ddy(place.z)) / (place.z * to_unit);
    // A pixel covers an ellipse. This is its long axis, by the one of two ways that does not subtract nearly equal numbers, and how much longer than
    // the short one it is.
    const float a = dot(right, right), b = dot(right, down), d = dot(down, down), apart = length(float2(a - d, 2 * b));
    const float2 axis = a >= d ? (apart + a - d) * right + 2 * b * down : (apart + d - a) * down + 2 * b * right;
    const float slant = smoothstep(0.4, 0.9, apart / max(a + d, 1e-12)); // from 1.5 to 4.4 times
    const float texel = exp2(number), covered = min(sqrt((a + d + apart) / 2) / texel, float(ordinary));
    float3 mean = middle.rgb;
    [branch] if (covered > 1 && slant > 0) {
        const float2 along = normalize(axis) * texel * to_unit;
        const int n = int(ceil(covered));
        float3 sum = 0;
        for (int i = 0; i < n; ++i) sum += colours.SampleLevel(filter, uv + ((i + 0.5) / n - 0.5) * covered * along, number).rgb;
        mean = lerp(mean, sum / n, saturate(covered - 1) * slant);
    }
    return whole(float4(mean, use_alpha ? middle.a : 128.0 / 255)); // without an alpha of its own a texture is solid
}
#else
float4 sampled(float3 place) { return whole(colours.SampleLevel(filter, place.xy / place.z, level(place.z))); }
#endif

#elif TEXTURED

float4 texel(int2 at) {
    const int3 place = int3(origin + int2(wrapped(at.x, wrap_mode.x, int(texture_size.x), wrap_region.x, wrap_region.y, texture_scale),
                                          wrapped(at.y, wrap_mode.y, int(texture_size.y), wrap_region.z, wrap_region.w, texture_scale)), 0);
#if TEXTURED == 2
    uint index;
    if (index_place == 0) index = indices.Load(place);
    else {
        index = uint(whole(colours.Load(place)).a);
        if (index_place == 2) index &= 15;
        if (index_place == 3) index >>= 4;
    }
    float4 c = whole(palettes.Load(int3(index, palette_row, 0)));
#else
    float4 c = whole(colours.Load(place));
#endif
    if (alpha_bits != 8) {
        const bool set = alpha_bits == 1 && c.a >= 128;
        c.a = set ? alpha_expansion.y : alpha_expansion.z && !any(c.rgb) ? 0 : alpha_expansion.x;
    }
    return c;
}

float4 sampled(float3 place) {
    float2 at = place_of(place);
    // The interpolation is not exact: a little away from zero keeps whole numbers whole when they are cut off.
    at += filter_linear ? float2(-0.5, -0.5) : float2(sign(at)) / 256.0;
    const float2 corner = filter_linear ? floor(at) : trunc(at), part = at - corner;
    const int2 first = int2(corner);
    float4 result = texel(first);
    [branch] if (filter_linear) {
        const float4 top = lerp(result, texel(first + int2(1, 0)), part.x);
        const float4 bottom = lerp(texel(first + int2(0, 1)), texel(first + int2(1, 1)), part.x);
        result = floor(lerp(top, bottom, part.y) + 0.5); // after the palette, never before it
    }
    return result;
}

#endif

bool passes(float alpha) {
    const float reference = float(alpha_reference);
    switch (alpha_compare) {
    case 0: return false;
    case 1: return true;
    case 2: return alpha < reference;
    case 3: return alpha <= reference;
    case 4: return alpha == reference;
    case 5: return alpha >= reference;
    case 6: return alpha > reference;
    default: return alpha != reference;
    }
}

struct Result {
    float4 colour : SV_Target0;
#if FACTOR
    float4 factor : SV_Target1;
#endif
};

// The card rounds to the nearest number, the GS down. The result is a multiple of the lowest bit of the factor in 1/128: a
// push from the middle between two such numbers to the half makes both the same, with the most room for errors of the card.
float push(float factor) {
    const uint bits = uint(factor), lowest = bits & (~bits + 1);
    return blend_rounding * (bits & 127 ? min(0.5 - float(lowest) / 256, 0.48) : 0);
}

float3 without_low_bits(float3 colour) { return floor(colour / 8) * 8; }

#if TEXTURED == 4 && TARGET == 0

Result main(Corner c) {
    float4 source = min(floor(sampled(c.texture_place) * floor(c.colour) / 128), 255);
    [branch] if (fog_on) {
        const float fog = floor(c.fog);
        source.rgb = floor(source.rgb * (fog / 256)) + floor(float3(fog_colour) * ((255 - fog) / 256));
    }
#if TESTED
    if (passes(source.a) == (keep_failing != 0)) discard;
#endif
    const float factor = factor_kind == 0 ? source.a : float(factor_fixed);
    float alpha = source.a / 255;
    [branch] if (source_factor || rounding || !source_one) { // without a source the result is black
        source.rgb *= float(source_one) + float(source_factor) * factor / 128;
        if (rounding == 2) source.rgb += push(factor);
        else source.rgb = rounding ? ceil(source.rgb) : floor(source.rgb);
        if (alpha_is_factor) alpha = factor / 128;
    }
    Result r;
    r.colour = float4(source.rgb / 255, alpha); // the card cuts it off at 1
#if FACTOR
    r.factor = factor / 128;
#endif
    return r;
}

#else

Result main(Corner c) {
    // The interpolation is not exact. A little more keeps whole numbers whole when they are cut off.
    float4 source = smooth_colour ? floor(clamp(c.colour + 1.0 / 128, 0, 255)) : float4(c.flat_colour);
#if TEXTURED
    const float4 t = sampled(c.texture_place);
    if (combine == 1) source.rgb = t.rgb;
    else source.rgb = min(floor(t.rgb * source.rgb / 128) + (combine >= 2 ? source.a : 0), 255);
    if (use_alpha) {
        if (combine == 0) source.a = min(floor(t.a * source.a / 128), 255);
        else if (combine == 2) source.a = min(t.a + source.a, 255);
        else source.a = t.a;
    }
#endif
    if (fog_on) {
        const float fog = floor(clamp(c.fog + 1.0 / 128, 0, 255));
        source.rgb = floor(fog * source.rgb / 256) + floor((255 - fog) * float3(fog_colour) / 256);
    }
#if TESTED
    if (passes(source.a) == (keep_failing != 0)) discard;
#endif
#if TARGET
    const float4 target = whole(target_before.Load(int3(c.position.xy, 0)));
#if TESTED
    if (target_alpha_test && (target.a >= 128) != (target_alpha_test == 2)) discard;
#endif
    const float factor = factor_kind == 0 ? source.a : factor_kind == 1 ? target.a : float(factor_fixed);
#else
    const float factor = factor_kind == 0 ? source.a : float(factor_fixed);
#endif
    float alpha = set_alpha && source.a < 128 ? source.a + 128 : source.a;
    Result r;
#if TARGET == 2
    float3 mixed = source.rgb;
    if (blend_form.w && !(only_high_alpha && source.a < 128)) {
        const float3 a = blend_form.x == 0 ? source.rgb : blend_form.x == 1 ? target.rgb : 0;
        const float3 b = blend_form.y == 0 ? source.rgb : blend_form.y == 1 ? target.rgb : 0;
        const float3 d = blend_form.z == 0 ? source.rgb : blend_form.z == 1 ? target.rgb : 0;
        mixed = clamp(floor((a - b) * factor / 128) + d, 0, 255);
    }
    const uint4 mask = keep;
    uint4 all = (uint4(mixed, alpha) & ~mask) | (uint4(target) & mask);
    if (sixteen_bit) all = uint4(all.rgb & 0xF8, all.a & 0x80);
    r.colour = float4(all) / 255;
#else
    float3 colour = source.rgb * (float(source_one) + float(source_factor) * factor / 128);
    if (rounding == 2) colour += push(factor);
    else colour = min(rounding == 1 ? ceil(colour) : floor(colour), 255);
    if (sixteen_bit) {
        colour = without_low_bits(colour);
        alpha = alpha >= 128 ? 128 : 0;
    }
    r.colour = float4(colour / 255, alpha_is_factor ? factor / 128 : alpha / 255);
#endif
#if FACTOR
    r.factor = factor / 128;
#endif
    return r;
}

#endif
