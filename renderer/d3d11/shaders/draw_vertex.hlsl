#include "constants.hlsli"
#include "draw.hlsli"

struct Vertex {
    uint2 position : POSITION;  // 12.4
    uint depth : DEPTH;
    uint4 colour : COLOUR;
    float3 stq : STQ;
    uint2 uv : UV;              // 10.4
    uint2 fog : FOG;
};

Corner main(Vertex v) {
    Corner c;
    const float2 pixel = float2(v.position) / 16 - offset;
    // Everything is linear on the screen, so w is 1 and the division by Q is left to the pixel shader.
    c.position = float4(pixel.x * to_clip.x - 1, 1 - pixel.y * to_clip.y, min(float(v.depth) / 4294967296.0, 1), 1);
    c.colour = float4(v.colour);
    c.flat_colour = v.colour;
    c.texture_place = texel_coordinates ? float3(v.uv, 1) : float3(v.stq.xy * texture_size, v.stq.z);
    c.fog = v.fog.x;
    if (ordinary) {
        // The interpolation is not exact. A little more keeps whole numbers whole when they are cut off.
        c.colour += 1.0 / 128;
        c.fog += 1.0 / 128;
        c.texture_place.xy *= to_unit;
    }
    return c;
}
