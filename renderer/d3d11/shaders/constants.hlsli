// The same as DrawConstants in pipeline.h.
cbuffer DrawConstants : register(b0) {
    float2 offset;         // of the vertices, in pixels
    float2 to_clip;        // 2 / size of the target
    float2 texture_size;   // in texels
    float texel_rounding;  // of U and V, in sixteenths
    float blend_rounding;  // the direction: 1 or -1
    uint2 wrap_mode;
    uint filter_linear;
    uint texture_scale;    // of a texture that the card has drawn
    int4 wrap_region;      // u: min, max; v: min, max
    int2 origin;           // of the texture in the picture that contains it, in the pixels of that picture
    uint palette_row;
    uint index_place;      // 0: a texture of indices; 1: the alpha of a target; 2, 3: its low or high half
    uint combine;
    uint use_alpha;
    uint smooth_colour;
    uint texel_coordinates; // 0: S T Q, 1: U V, 2: U V in whole sixteenths
    uint3 alpha_expansion;  // alpha0, alpha1, black is clear
    uint alpha_bits;        // 8: as it is, 1, or 0: none
    uint3 fog_colour;
    uint fog_on;
    uint alpha_compare;
    uint alpha_reference;
    uint keep_failing;     // draws the pixels that fail
    uint target_alpha_test; // 0: off, 1: clear, 2: set
    uint factor_kind;      // 0: source alpha, 1: target alpha, 2: fixed
    uint factor_fixed;
    uint set_alpha;
    uint sixteen_bit;
    int source_one;
    int source_factor;
    uint rounding;         // 0: down, 1: up, 2: blend_rounding
    uint only_high_alpha;
    uint4 blend_form;      // a, b, d of the GS's formula; w: on
    uint4 keep;            // bits of the target that stay
    float4 inside;         // of a finished texture: the middles of the outermost texels that clamping lets through, x0 y0 x1 y1
    float2 to_unit;        // 1 / size of the finished texture
    uint alpha_is_factor;  // it takes the factor to the card's blending: nobody writes it, or the blending makes the alpha of it again
    uint ordinary;         // 1 for the short shader, or its tap limit for a slanted texture. The vertex shader treats both alike.
    float last_level;      // of a finished texture's smaller pictures; 0: it has none
    float level_slope;     // how much further for twice the distance
    float level_offset;
    uint whole_levels;     // one picture, never two mixed
};
