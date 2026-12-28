// Pictures of mods in the place of the game's textures. Such a picture has several points for each texel, and smaller sizes of itself, so that it does not flicker
// where the screen has fewer pixels than it has points. The same constants as in ReplacedConstants in replaced.h.
cbuffer ReplacedConstants : register(b1) {
    float2 sent;       // the texels that the game has sent. The picture covers these, and `inside` and `to_unit` are for them
    float points;      // of the picture for one texel, in each direction
    float own_size;    // which of its sizes has one point for a texel: 0 is the largest, and each one after it is half as large
    float full_alpha;  // makes the alpha that the texture has now of the one in the picture
    float least_alpha; // that can come out of it with the game's own smaller pictures
    float most_alpha;
    uint by_hand;      // the card cannot wrap this one: the texture begins again somewhere else, or the draw reads more than the game has sent at once. Then
                       // the game's own smaller pictures are left out, as with the game's textures that the shader has to wrap
    uint whole_sizes;  // so many of its smaller sizes have a whole number of points for each texel
    uint3 unused;
    float4 pale[4];    // colour * pale + haze: how the game's own smaller pictures differ from its large one. The first pair changes nothing
    float4 haze[4];
};
// The texture as the game shows it, with its own smaller pictures: only if it has some, or if by_hand, for the texels that the picture does not cover.
Texture2D<float4> game_texture : register(t4);
// Its large one with smaller sizes that the port has made of it, as it makes those of a picture: only if the game has its own.
Texture2D<float4> reduced_texture : register(t5);

// How far it is to the next pixel at the right and to the next one below, in points of the picture. Before the division by Q everything grows evenly on the screen, so
// this is also right in the last pixel of a triangle. `unit`: points for one step of x and y.
float2x2 steps(float3 place, float2 unit) {
    const float q = abs(place.z) > 1e-8 ? place.z : 1;
    const float2 at = place.xy / q;
    return float2x2((ddx(place.xy) - at * ddx(place.z)) / q * unit, (ddy(place.xy) - at * ddy(place.z)) / q * unit);
}

// The size with one point for each pixel. `number` is that of the game's own smaller picture here: at any distance the picture is as sharp as the game's at least, and
// at most so many times as sharp as it is larger. So what the game shows without smaller pictures looks as it did, far away.
float size_for(float points_for_a_pixel, float number) { return clamp(log2(max(points_for_a_pixel, 1e-12)), number, own_size + number); }

float4 from_picture(float4 colour) { return float4(colour.rgb, colour.a * full_alpha) * 255; }

// The game's smaller pictures are painted for the distance. Mostly they are mixed with the colour of the haze there, but a sky also has more clouds in them, and the dots
// of a screen have stronger colours. What that did to the game's large picture, it does to this one as well: each channel gets as pale as the game's does, and where the
// picture is like the game's, what else is painted into the smaller ones comes on top of it. So a picture that is the same as the game's looks the same everywhere.
struct Here { // at one place, from 0 to 1
    float4 picture;
    float4 reduced, game; // of the two textures, if the game takes a smaller picture here
    float alike;          // how much the picture is like the game's there
};
Here here(float2 uv, float size, float number) {
    Here h;
    h.picture = colours.SampleLevel(filter, uv, size);
    h.reduced = h.game = 0, h.alike = 0;
    [branch] if (number > 0) {
        h.reduced = reduced_texture.SampleLevel(filter, uv, number), h.game = game_texture.SampleLevel(filter, uv, number);
        const float4 apart = abs(from_picture(colours.SampleLevel(filter, uv, own_size + number)) - h.reduced * 255) * float4(1, 1, 1, 2);
        h.alike = saturate(1.5 - max(max(apart.r, apart.g), max(apart.b, apart.a)) / 32); // all up to 16 apart, and nothing from 48 on
    }
    return h;
}

// From 0 to 255. Of a picture that is the same as the game's, nothing but the game's own smaller one is left, to the last bit.
float4 as_the_game(Here h, float number) {
    float4 colour = from_picture(h.picture);
    if (number > 0) {
        const uint i = uint(number), next = min(i + 1, 3);
        precise const float4 more = colour - h.alike * (h.reduced * 255), own = h.game * 255; // the first is nothing then
        colour = more * lerp(pale[i], pale[next], number - i) + (1 - h.alike) * lerp(haze[i], haze[next], number - i) + h.alike * own;
        colour = clamp(colour, float4(0, 0, 0, least_alpha), float4(255, 255, 255, most_alpha));
    }
    return floor(colour + 0.5);
}

#if TEXTURED == 3

int2 along(int first, uint mode, int size, int low, int high, int scale) { // a point and the next one, in one direction
    return int2(wrapped(first, mode, size, low, high, scale), wrapped(first + 1, mode, size, low, high, scale));
}
int2 columns(int first, int scale) { return along(first, wrap_mode.x, int(texture_size.x), wrap_region.x, wrap_region.y, scale); }
int2 rows(int first, int scale) { return along(first, wrap_mode.y, int(texture_size.y), wrap_region.z, wrap_region.w, scale); }

// `at`: in points of which each texel has `scale`. The first point, and in `part` how far it is to the next ones
int2 first_point(float2 at, int scale, out float2 part) {
    at = at * scale + (filter_linear ? float2(-0.5, -0.5) : float2(sign(at)) / 256.0);
    const float2 corner = filter_linear ? floor(at) : trunc(at);
    part = filter_linear ? at - corner : 0;
    return int2(corner);
}
float4 mixed(float4 left_upper, float4 right_upper, float4 left_lower, float4 right_lower, float2 part) {
    return lerp(lerp(left_upper, right_upper, part.x), lerp(left_lower, right_lower, part.x), part.y);
}

// What the game shows at a place that the picture does not cover
float4 of_the_game(float2 at) {
    float2 part;
    const int2 first = first_point(at, 1, part);
    const int2 x = columns(first.x, 1), y = rows(first.y, 1);
    return mixed(whole(game_texture.Load(int3(x.x, y.x, 0))), whole(game_texture.Load(int3(x.y, y.x, 0))),
                 whole(game_texture.Load(int3(x.x, y.y, 0))), whole(game_texture.Load(int3(x.y, y.y, 0))), part);
}

float4 point_of(int x, int y, uint size) { // the numbers of a picture are whole ones, and only its alpha can have a fraction after that
    const float4 colour = whole(colours.Load(int3(x, y, size)));
    return float4(colour.rgb, colour.a * full_alpha);
}
float4 by_the_shader(float2 at, float wanted_size) {
    const uint size = min(uint(wanted_size + 0.5), whole_sizes);
    const int scale = int(points) >> size;
    float2 part;
    const int2 first = first_point(at, scale, part);
    const int2 x = columns(first.x, scale), y = rows(first.y, scale);
    const bool2 covers_x = x < int(sent.x) * scale, covers_y = y < int(sent.y) * scale;
    float4 result;
    [branch] if (filter_linear ? any(covers_x) && any(covers_y) : covers_x.x && covers_y.x) {
        float4 colour[4];
        [unroll] for (int i = 0; i < 4; ++i) {
            const int2 next = int2(i & 1, i >> 1);
            // At the seam the filter mixes a point of the picture with what the game has beside it.
            [branch] if (covers_x[next.x] && covers_y[next.y]) colour[i] = point_of(x[next.x], y[next.y], size);
            else colour[i] = of_the_game((first + next + 0.5) / scale);
        }
        result = mixed(colour[0], colour[1], colour[2], colour[3], part);
    } else result = of_the_game(at);
    return result;
}

float4 sampled(float3 place) {
    const float number = level(place.z);
    const float2x2 far = steps(place, texel_coordinates ? points / 16 : points);
    float2 at = place_of(place);
    float size = size_for(sqrt(max(dot(far[0], far[0]), dot(far[1], far[1]))), number);
    float4 result;
    [branch] if (by_hand) result = floor(by_the_shader(at, size) + 0.5);
    else {
        if (!filter_linear) { // the middle of a point: nothing to filter
            at = (trunc(at * points + float2(sign(at)) / 256) + 0.5) / points;
            size = number > 0 ? own_size + number : 0;
        }
        // Not beyond the middle of the outermost points that clamping lets through. In a smaller size these are larger.
        const float2 beside = min(exp2(ceil(size)) / points, inside.zw - inside.xy) / 2;
        at = clamp(at, inside.xy + beside, inside.zw - beside);
        result = as_the_game(here(at * to_unit, size, number), number);
    }
    return result;
}

#elif defined(SLANTED)

// The same as for the game's own textures (draw_pixel.hlsl), but in points of the picture, and the size goes by the short side of what a pixel covers.
float4 sampled(float3 place) {
    const float number = level(place.z);
    const float2 uv = place.xy / place.z, unit = points / to_unit;
    const float2x2 far = steps(place, unit);
    const float a = dot(far[0], far[0]), b = dot(far[0], far[1]), d = dot(far[1], far[1]), apart = length(float2(a - d, 2 * b));
    const float2 axis = a >= d ? (apart + a - d) * far[0] + 2 * b * far[1] : (apart + d - a) * far[1] + 2 * b * far[0];
    const float slant = smoothstep(0.4, 0.9, apart / max(a + d, 1e-12));
    const float most = float(ordinary), along = sqrt((a + d + apart) / 2), across = max(abs(determinant(far)) / max(along, 1e-12), along / most);
    const float size = size_for(lerp(along, across, slant), number), covered = min(along / exp2(size), most);
    Here h = here(uv, size, number);
    [branch] if (covered > 1 && slant > 0) {
        const float2 row = normalize(axis) * exp2(size) / unit;
        const int n = int(ceil(covered));
        float3 picture = 0, reduced = 0, game = 0;
        for (int i = 0; i < n; ++i) {
            const float2 next = uv + ((i + 0.5) / n - 0.5) * covered * row;
            picture += colours.SampleLevel(filter, next, size).rgb;
            [branch] if (h.alike > 0) reduced += reduced_texture.SampleLevel(filter, next, number).rgb, game += game_texture.SampleLevel(filter, next, number).rgb;
        }
        const float part = saturate(covered - 1) * slant;
        h.picture.rgb = lerp(h.picture.rgb, picture / n, part);
        h.reduced.rgb = lerp(h.reduced.rgb, reduced / n, part), h.game.rgb = lerp(h.game.rgb, game / n, part);
    }
    const float4 result = as_the_game(h, number);
    return float4(result.rgb, use_alpha ? result.a : 128);
}

#else

float4 sampled(float3 place) {
    const float number = level(place.z);
    const float2x2 far = steps(place, points / to_unit);
    const float size = size_for(sqrt(max(dot(far[0], far[0]), dot(far[1], far[1]))), number);
    return as_the_game(here(place.xy / place.z, size, number), number);
}

#endif
