// The last conversion to the player's screen. Neither the GS nor saved pictures go through this shader.
#include "copy.hlsl"

cbuffer LookConstants : register(b1) {
    float brightness, contrast, strength, television;
};

// Sideways a little more than a pixel of the console runs together: the mean of all columns that far around, and each one counts by as much of it
// as lies there. With single samples a thin line would come out as two where the picture is finer than the screen. From one line to the next it is
// as sharp as without a look.
float3 soft(float2 place) {
    const int n = int(samples), top = int(inside.y / line_height + 0.5), lines = int((inside.w + 1 - inside.y) / line_height + 0.5);
    const float last = floor((lines - 1 - field) / 2); // of the lines of a field
    const float width = length(float2(step.x, 1.15 * line_height)), left = place.x - width / 2, right = left + width;
    float3 sum = 0;
    for (int i = 0; i < n; ++i) {
        // Between which rows, and how far from the first to the second
        float at = place.y + ((i + 0.5) / n - 0.5) * step.y - 0.5;
        float2 rows = floor(at) + float2(0, 1);
        if (field >= 0) {
            at = ((at + 0.5) / line_height - top - 0.5 - field) / 2;
            rows = (top + clamp(floor(at) + float2(0, 1), 0, last) * 2 + field + 0.5) * line_height;
        }
        const int2 y = clamp(int2(floor(rows)), inside.y, inside.w);
        for (int x = int(floor(left)); x < right; ++x) {
            const int column = clamp(x, inside.x, inside.z);
            const float3 colour = lerp(colours.Load(int3(column, y.x, 0)).rgb, colours.Load(int3(column, y.y, 0)).rgb, frac(at));
            sum += colour * (min(x + 1, right) - max(x, left));
        }
    }
    return sum / (n * width);
}

float4 look(Corner c) : SV_Target {
    const float2 size = inside.zw - inside.xy + 1;
    float2 at = first + c.position.xy * step - inside.xy;
    float light = 1;
    if (television == 3) {
        // Bow the edges inward. The entire picture still fits, including a caption against its very edge.
        const float2 p = at * 2 / size - 1;
        at += 0.02 * size * p * p.yx * p.yx;
        const float2 edge = min(at, size - at) / step;
        light = saturate(min(edge.x, edge.y) + 0.5) * (1 - 0.045 * dot(p, p));
    }
    // The dark between the lines. A plain wave without anything finer in it cannot beat against the pixels of the screen, as long as a line has
    // three of them, and it never goes above the light of the picture, where white would cut it off.
    if (television >= 2 && line_height >= 3 * step.y) {
        const float depth = lerp(0.07, 0.14, saturate(line_height / step.y - 3));
        light *= 1 - depth * (0.5 + 0.5 * cos(6.2831853 * at.y / line_height));
    }
    float3 rgb;
    [branch] if (television > 0) rgb = soft(at + inside.xy);
    else if (field >= 0) rgb = show_field(c).rgb;
    else if (samples == 1) rgb = enlarge(c).rgb;
    else rgb = show(c).rgb;
    const float grey = dot(rgb, float3(0.2126, 0.7152, 0.0722));
    rgb = saturate((lerp(grey, rgb, strength) - 0.5) * contrast + 0.5);
    // Leave headroom in the highlights as the shadows are lifted.
    rgb *= light * (brightness - max(0, brightness - 1) * rgb);
    // Round once, with the same small error in all three channels. Keep the grain still on a paused screen.
    const float noise = frac(52.982 * frac(dot(floor(c.position.xy), float2(0.06711056, 0.00583715))));
    return float4(floor(rgb * 255 + clamp(noise, 0.0001, 0.9999)) / 255, 1);
}
