// Moves pictures between the layouts of the card and the plain words of the GS, and shows the finished one.
cbuffer CopyConstants : register(b0) {
    float2 to_clip;      // 2 / size of the target
    float scale;         // copies: pixels of the card for one of the GS
    float samples;       // show: in each direction for one pixel
    float2 first, step;  // show: place of the first pixel and way to the next one, in pixels of the picture
    int4 inside;         // show: the picture's edges
    float field;         // show_field: 0 for the even lines, 1 for the odd ones
    float line_height;   // and how many pixels of the picture make a line of the game
    float channel;       // to_alpha: 0 to 3
};
Texture2D<uint> words : register(t0);
Texture2D<float4> colours : register(t1);
Texture2D<float> depths : register(t2);

struct Corner {
    float4 position : SV_Position;
    float2 source : SOURCE;
};

Corner vertex(float4 v : POSITION) { // xy: in the target, zw: in the source
    Corner c;
    c.position = float4(v.x * to_clip.x - 1, 1 - v.y * to_clip.y, 0, 1);
    c.source = v.zw;
    return c;
}

float4 load_colour(Corner c) : SV_Target {
    const uint w = words.Load(int3(c.source, 0));
    return float4(w & 255, w >> 8 & 255, w >> 16 & 255, w >> 24) / 255;
}

float load_depth(Corner c) : SV_Depth {
    return min(float(words.Load(int3(c.source, 0))) / 4294967296.0, 1);
}

uint store_colour(Corner c) : SV_Target {
    const uint4 v = uint4(colours.Load(int3((floor(c.source) + 0.5) * scale, 0)) * 255 + 0.5);
    return v.r | v.g << 8 | v.b << 16 | v.a << 24;
}

uint store_depth(Corner c) : SV_Target {
    const float d = depths.Load(int3((floor(c.source) + 0.5) * scale, 0));
    return d >= 1 ? 0xFFFFFFFF : uint(d * 4294967296.0);
}

// One channel of a picture for the alpha of another one.
float4 to_alpha(Corner c) : SV_Target {
    const float4 v = colours.Load(int3(c.source, 0));
    return channel < 1 ? v.rrrr : channel < 2 ? v.gggg : channel < 3 ? v.bbbb : v.aaaa;
}

// The colour at a place of the picture, with the linear filter
float3 filtered(float2 at) {
    const float2 corner = floor(at), part = at - corner;
    const int2 a = clamp(int2(corner), inside.xy, inside.zw), b = clamp(int2(corner) + 1, inside.xy, inside.zw);
    return lerp(lerp(colours.Load(int3(a, 0)).rgb, colours.Load(int3(b.x, a.y, 0)).rgb, part.x),
                lerp(colours.Load(int3(a.x, b.y, 0)).rgb, colours.Load(int3(b, 0)).rgb, part.x), part.y);
}

// The average of evenly spread, linearly filtered samples: sharp when enlarged, smooth when made smaller.
float4 show(Corner c) : SV_Target {
    const int n = int(samples);
    float3 sum = 0;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const float2 at = first + (floor(c.position.xy) + (float2(x, y) + 0.5) / n) * step - 0.5;
            sum += filtered(at);
        }
    }
    return float4(sum / (n * n), 1);
}
// The same with one sample, which is enough for a picture that is enlarged. This draws every pixel of the window: without the loops it is less work for a weak card.
float4 enlarge(Corner c) : SV_Target {
    return float4(filtered(first + (floor(c.position.xy) + 0.5) * step - 0.5), 1);
}

// Of a picture whose lines come from two moments, one field: its own lines, and between them the mean of the two beside them.
float3 of_line(float x, int number) {
    const float at = x - 0.5, left = floor(at);
    const int y = clamp(int((number + 0.5) * line_height), inside.y, inside.w);
    const int a = clamp(int(left), inside.x, inside.z), b = clamp(int(left) + 1, inside.x, inside.z);
    return lerp(colours.Load(int3(a, y, 0)).rgb, colours.Load(int3(b, y, 0)).rgb, at - left);
}
float4 show_field(Corner c) : SV_Target {
    const int n = int(samples), top = int(inside.y / line_height + 0.5), lines = int((inside.w + 1 - inside.y) / line_height + 0.5);
    const float last = floor((lines - 1 - field) / 2); // of the lines of this field
    float3 sum = 0;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const float2 at = first + (floor(c.position.xy) + (float2(x, y) + 0.5) / n) * step;
            const float place = (at.y / line_height - top - 0.5 - field) / 2, above = floor(place);
            sum += lerp(of_line(at.x, top + int(clamp(above, 0, last) * 2 + field)), of_line(at.x, top + int(clamp(above + 1, 0, last) * 2 + field)), place - above);
        }
    }
    return float4(sum / (n * n), 1);
}
