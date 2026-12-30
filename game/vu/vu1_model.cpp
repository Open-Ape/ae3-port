// The main renderer of VU1: works through a list of commands in data memory. README.md describes the data.
#include "vu1_common.h"
#include "jacket.h"

namespace vu {
namespace {

// ---------------------------------------------------------------- data memory

// Fixed places, in words of 128 bits. "Vertices" are those of the current object part; it has at most 80.
enum {
    POSITIONS = 476,        // x y z 1, in the part's own space
    NORMALS = 556,          // x y z
    CLIP = 636,             // position after the camera: inside the picture if |x|, |y|, |z| <= w
    LIGHT = 716,            // sum of all lights, r g b a
    GENERATED = 796,        // texture coordinates that a command calculates: s t q
    CLIPPED_PACKET = 876,   // packet with the rest of one clipped triangle
    POLYGON_A = 918, POLYGON_B = 948, // clipper: corners of 3 words, position, color, texture coordinates

    OBJECT_TO_WORLD = 978,
    WORLD_TO_OBJECT = 982,
    NORMAL_MATRIX = 986,    // 3 columns
    WORLD_TO_OBJECT_TURN = 989, // 3 columns, for directions
    WORLD_TO_SCREEN = 994,
    WORLD_TO_CLIP = 998,
    CLIP_TO_SCREEN = 1002,  // scale, then offset
    SPRITE_X = 1006, SPRITE_Y = 1007, SPRITE_Z = 1008, // sides of a sprite; the depth command uses their z, z and x
    SPRITE_TEXTURE = 1009,  // s0 t0 s1 t1
    BOUNDS = 1010,          // center and radius of the part, for cone lights
    PART = 1011,            // x: first vertex, y: bit 15 = triangles have to be clipped, w: number of vertices
    GIF_TAG = 1012,         // of the triangles: y z w; bit 0 of y = one color for the whole triangle
    COLOR_SCALE = 1013,
    AMBIENT = 1014,
    SHINE = 1015,           // the curve of the highlights: x c + x^2 c' + x^4 c'' + x^8 c'''
    FOG = 1016,             // z: constant, w: factor of 1 / w
    EYE = 1017,
    BATCH = 1018,           // from the start of the buffer: x texture coordinates, y colors, z indices; w: number of indices
    SAVED = 1020,           // the clipper keeps three words of numbers here
    BUFFERS = 1023          // z: packet to fill next, w: the one after it. The word itself is an empty packet
};

struct Corner { v4 place, color, texture; };

struct Model {
    Data data;
    const Output &output;
    int base;               // start of the input buffer
    int at;                 // next word of the command list
    int return_address;     // only for the numbers the clipper keeps

    // The current part.
    int first() const { return data.integer(PART, X); }
    int vertices(const char *who, int least = 1) const
    {
        const int n = data.integer(PART, W);
        if (n < least) stop(who, "number of vertices", (uint32_t)n);
        return n;
    }
    Matrix matrix(int address) const { return {data[address], data[address + 1], data[address + 2], data[address + 3]}; }
    Matrix turning(int address) const { return {data[address], data[address + 1], data[address + 2], zero()}; }
    v4 to_object(v4 world) const // a point; the offset is added, not multiplied by 1
    {
        const Matrix m = matrix(WORLD_TO_OBJECT);
        return add(turn(m, world), m.w);
    }
    void add_light(int vertex, v4 light) { const int a = first() + LIGHT + vertex; data.set(a, add(data[a], light)); }
    v4 position(int vertex) const { return data[first() + POSITIONS + vertex]; }
    v4 normal(int vertex) const { return data[first() + NORMALS + vertex]; }

    Jacket::Part part = Jacket::Part::other; // of Kei's outfit, only with the option of the port
    v4 dressed(v4 p, v4 uv, int index) const
    {
        if (part == Jacket::Part::other) return p;
        if (part != Jacket::Part::jacket) return further(p, Jacket::behind(part, uv));
        const v4 world = transform(matrix(OBJECT_TO_WORLD), data[POSITIONS + (index & 0x7fff)]);
        return add(p, turn(matrix(WORLD_TO_CLIP), output.jacket->shift(uv, world)));
    }
    // The same place in the picture, with the depth of a point that lies `distance` further from the eye.
    v4 further(v4 p, float distance) const
    {
        if (!(distance > 0) || !(p[W] > 0)) return p;
        const Matrix camera = matrix(WORLD_TO_CLIP); // for all points: z = a * w + b, and w grows with the distance
        const v4 depth = {camera.x[Z], camera.y[Z], camera.z[Z], 0}, away = {camera.x[W], camera.y[W], camera.z[W], 0};
        const float square = Jacket::dot(away, away), step = distance * std::sqrt(square);
        if (!(step > 0)) return p;
        const float b = camera.w[Z] - Jacket::dot(depth, away) / square * camera.w[W];
        return blend(EE_Z, p, all(p[Z] - b * step / (p[W] + step)));
    }

    void transform_vertices();
    void clear_light();
    void lights_parallel(bool shine);
    void light_point();
    void light_point_shine();
    void light_cone();
    void light_cone_shine();
    void light_sky();
    void light_near();
    void scale_colors();
    void hide_back_faces(float direction);
    void copy_words(int start, int end);
    void texture_matrix();
    void texture_from_matrix(int matrix_address, bool normals);
    void texture_combine(int matrix_address, bool normals);
    void texture_shine();
    void inflate();
    void stretch_away();
    void pull_forward();
    void shadow_colors();
    void sprite();
    void quad();
    void draw(bool generated);
    bool reaches_out() const;
    void draw_whole(bool generated, int tag_y);
    void draw_clipped(bool generated, int tag_y);
    void clip_triangle(const Corner corners[3], const int saved[10], v4 fog);

    void kick(int address) { send(data.memory, output, address); }
    int take_buffer() const { return data.integer(BUFFERS, Z); }
    void swap_buffers(int used)
    {
        const int next = data.integer(BUFFERS, W);
        data.set_integer(BUFFERS, W, used);
        data.set_integer(BUFFERS, Z, next);
    }
    v4 shine(v4 x) const // the highlight curve, never negative
    {
        const v4 c = data[SHINE], x2 = mul(x, x), x4 = mul(x2, x2), x8 = mul(x4, x4);
        return maximum(madd(madd(madd(mul(x, xxxx(c)), x2, yyyy(c)), x4, zzzz(c)), x8, wwww(c)), zero());
    }
};

// For numbers whose w is not used, and may be anything.
v4 xyz_of(v4 v) { return blend(EE_W, v, zero()); }

// ---------------------------------------------------------------- vertices

void Model::transform_vertices()
{
    const Matrix object = matrix(OBJECT_TO_WORLD), camera = matrix(WORLD_TO_CLIP);
    const Matrix m = {turn(camera, object.x), turn(camera, object.y), turn(camera, object.z), transform(camera, object.w)};
    const int n = vertices("transform vertices"), v = first();
    const bool usual = ordinary(m);
    for (int i = 0; i < n; i++) {
        const v4 p = data[v + POSITIONS + i];
        data.set(v + CLIP + i, usual && ordinary(p) ? transform<Ordinary>(m, p) : transform(m, p));
        data.set(v + LIGHT + i, zero());
    }
}

// Moves every vertex along its normal. The original writes one vertex more than there are.
void Model::inflate()
{
    const v4 command = data[at]; // the distances are y z w of the next command's word
    const v4 distance = add(zero(), rotate(command));
    const int n = vertices("inflate"), v = first();
    for (int i = 0; i <= n; i++)
        data.set_xyz(v + POSITIONS + i, madd(add(data[v + POSITIONS + i], zero()), data[v + NORMALS + i], distance));
}

// Shadow volumes: moves the vertices that face away from the light along its rays.
void Model::stretch_away()
{
    const v4 light = data[at++]; // w: how far
    const Matrix m = {data[WORLD_TO_OBJECT_TURN], data[WORLD_TO_OBJECT_TURN + 1], data[WORLD_TO_OBJECT_TURN + 2], data[WORLD_TO_OBJECT + 3]};
    const v4 from = transform_point(m, light);
    const int n = vertices("stretch away", 2), v = first();
    for (int i = 0; i < n; i++) {
        const v4 p = data[v + POSITIONS + i], ray = sub(from, p);
        const v4 facing = sum_plain(mul(data[v + NORMALS + i], ray));
        // The flags of the unit as a number: 8 if it faces away, 1/2 more if the angle is exactly right.
        const float step = (sign_of(facing, 0) ? 8.0f : 0.0f) + (is_zero(facing, 0) ? 0.5f : 0.0f);
        const v4 direction = mul(ray, inverse_root(sum_ones(mul(ray, ray)), 0));
        data.set_xyz(v + POSITIONS + i, madd(add(p, zero()), direction, mul(all(step), wwww(light))));
    }
}

// Brings a part nearer to the camera without changing its place in the picture (for things drawn onto others).
void Model::pull_forward()
{
    const int n = vertices("pull forward", 2), v = first() + CLIP;
    v4 nearest = wwww(data[v]);
    for (int i = 0; i < n; i++) nearest = minimum(nearest, sub(wwww(data[v + i]), all(1.0f)));
    const v4 shift = minimum(maximum(sub(zero(), nearest), xxxx(data[SPRITE_Z])), zero());
    const v4 w0 = wwww(data[v]), factor = divide(add(w0, shift), 0, w0, 0);
    const v4 scale = zzzz(data[SPRITE_X]), offset = zzzz(data[SPRITE_Y]);
    for (int i = 0; i < n; i++) {
        const v4 p = mul(data[v + i], factor);
        data.set(v + i, blend(EE_Z, p, madd(mul(scale, wwww(p)), offset, all(1.0f))));
    }
}

// ---------------------------------------------------------------- light

void Model::clear_light() // the original clears one vertex more than there are
{
    const int n = data.integer(PART, W), v = first();
    for (int i = 0; i <= n; i++) data.set(v + LIGHT + i, zero());
}

// Up to four parallel lights at once. Words 0-2: x y z of their directions, one light per lane; 3-6: their colors.
void Model::lights_parallel(bool shiny)
{
    const Matrix directions = {data[at], data[at + 1], data[at + 2], zero()};
    const Matrix colors = matrix(at + 3);
    at += 7;
    const Matrix normals = turning(NORMAL_MATRIX);
    const Matrix m = {turn(directions, normals.x), turn(directions, normals.y), turn(directions, normals.z), zero()};
    const int n = vertices("parallel lights");
    for (int i = 0; i < n; i++) {
        const v4 facing = turn(m, normal(i));
        add_light(i, transform(colors, shiny ? shine(facing) : maximum(facing, zero())));
    }
}

// A light at a point; gets weaker with the square of the distance. Words: place, color.
void Model::light_point()
{
    const v4 place = to_object(data[at]), color = data[at + 1];
    at += 2;
    const int n = vertices("point light");
    for (int i = 0; i < n; i++) {
        const v4 ray = sub(place, position(i));
        const v4 facing = maximum(sum_plain(mul(ray, normal(i))), zero());
        const v4 near = add(zero(), inverse_root(sum_ones(mul(ray, ray)), 0));
        add_light(i, mul(color, mul(mul(near, near), facing)));
    }
}

// The highlight of a light at a point. Words: place, color.
void Model::light_point_shine()
{
    const v4 place = transform_point(matrix(WORLD_TO_OBJECT), data[at]), color = data[at + 1];
    at += 2;
    const v4 eye = turn(turning(WORLD_TO_OBJECT_TURN), data[EYE]);
    const int n = vertices("highlight of a point light");
    for (int i = 0; i < n; i++) {
        const v4 ray = sub(place, position(i)), near = inverse_length(ray);
        const v4 middle = add(eye, mul(ray, near));
        const v4 direction = mul(middle, inverse_root(sum_ones(mul(middle, middle)), 0));
        const v4 strength = shine(sum_plain(mul(normal(i), direction)));
        add_light(i, mul(color, mul(strength, near)));
    }
}

// A light with a cone. Words: place, color, direction, x: cosine of the edge, y: sharpness of the edge,
// z: square of the cosine for the test of the whole part, w: factor of the part's radius for it.
void Model::light_cone()
{
    const Matrix to_part = turning(WORLD_TO_OBJECT_TURN);
    const v4 place = add(turn(to_part, data[at]), data[WORLD_TO_OBJECT + 3]);
    const v4 color = data[at + 1], axis = turn(to_part, sub(zero(), data[at + 2])), cone = data[at + 3];
    at += 4;

    // Is the part in the cone at all? The tip is moved back so far that the sphere around the part touches the cone.
    const v4 one = all(1.0f), bounds = data[BOUNDS];
    const v4 tip = sub(bounds, mul(axis, mul(wwww(bounds), wwww(cone))));
    const v4 way = sub(place, tip), square = mul(way, way), along = mul(way, axis);
    const v4 distance2 = sum_mixed(square), depth_sum = add(xxxx(along), yyyy(along)), depth = madd(depth_sum, one, zzzz(along));
    if (madd_signs(depth_sum, one, zzzz(along)) & 1) return;
    if (sign_of(sub(mul(depth, depth), mul(distance2, zzzz(cone))), 0)) return;

    const int n = vertices("cone light");
    for (int i = 0; i < n; i++) {
        const v4 ray = sub(place, position(i)), near = inverse_root(sum_ones(mul(ray, ray)), 0), direction = mul(ray, near);
        const v4 inside = mul(sub(sum_mixed(mul(direction, axis)), xxxx(cone)), yyyy(cone));
        const v4 t = mul(direction, normal(i)), facing = madd(add(yyyy(t), xxxx(t)), one, zzzz(t));
        const v4 amount = mul(clamp(inside, 0.0f, 1.0f), clamp(facing, 0.0f, 1.0f));
        add_light(i, mul(color, mul(add(zero(), near), amount)));
    }
}

// The highlight of a light with a cone. Words as above; z and w of the last one are not used.
void Model::light_cone_shine()
{
    const Matrix to_part = turning(WORLD_TO_OBJECT_TURN);
    const Matrix with_offset = {to_part.x, to_part.y, to_part.z, data[WORLD_TO_OBJECT + 3]};
    const v4 place = transform_point(with_offset, data[at]), color = data[at + 1];
    const v4 axis = turn(to_part, sub(zero(), data[at + 2])), cone = data[at + 3], eye = turn(to_part, data[EYE]);
    at += 4;
    const int n = vertices("highlight of a cone light");
    for (int i = 0; i < n; i++) {
        const v4 ray = sub(place, position(i)), near = inverse_length(ray), direction = mul(ray, near);
        const v4 inside = minimum(mul(maximum(sub(sum_plain(mul(axis, direction)), xxxx(cone)), zero()), yyyy(cone)), all(1.0f));
        const v4 middle = add(eye, direction);
        const v4 to_middle = mul(middle, inverse_root(sum_ones(mul(middle, middle)), 0));
        const v4 strength = shine(mul(sum_plain(mul(normal(i), to_middle)), inside));
        add_light(i, mul(color, mul(near, strength)));
    }
}

// Light from the sky and from the ground. Words: direction of the sky, color of the sky, color of the ground.
void Model::light_sky()
{
    const v4 up = turn(turning(WORLD_TO_OBJECT_TURN), data[at]), sky = data[at + 1], ground = data[at + 2];
    at += 3;
    const int n = vertices("sky light"), v = first();
    const v4 half = add(zero(), all(0.5f));
    const auto light = [&](auto with, v4 before, v4 normal) {
        using With = decltype(with);
        const v4 facing = sum_plain<With>(With::mul(up, normal));
        const v4 above = With::madd(half, facing, all(0.5f)), below = With::msub(half, facing, all(0.5f));
        return With::madd(With::madd(With::add(before, zero()), sky, above), ground, below);
    };
    const bool usual = ordinary(up, sky, ground);
    for (int i = 0; i < n; i++) {
        const v4 before = data[v + LIGHT + i], direction = xyz_of(normal(i));
        data.set(v + LIGHT + i, usual && ordinary(before, direction) ? light(Ordinary{}, before, direction) : light(General{}, before, direction));
    }
}

// A color that depends only on the distance. Words: place, color, x d^2 + y d + z, limited to 0 .. w.
void Model::light_near()
{
    const v4 place = to_object(data[at]), color = data[at + 1], curve = data[at + 2];
    at += 3;
    const int n = vertices("light by distance");
    for (int i = 0; i < n; i++) {
        const v4 ray = sub(place, position(i)), square = sum_mixed(mul(ray, ray)), distance = square_root(square, 0);
        const v4 amount = add(add(mul(square, xxxx(curve)), mul(yyyy(curve), distance)), zzzz(curve));
        add_light(i, mul(color, minimum(maximum(amount, zero()), wwww(curve))));
    }
}

// ---------------------------------------------------------------- the batch: colors, texture coordinates, indices

int batch_count(const Data &data, const char *who, int least)
{
    const int n = data.integer(BATCH, W);
    if (n < least) stop(who, "number of indices", (uint32_t)n);
    return n;
}

void Model::scale_colors() // Words: factor, offset
{
    const v4 factor = data[at], offset = add(data[at + 1], zero());
    at += 2;
    const int n = batch_count(data, "scale colors", 2), colors = base + data.integer(BATCH, Y);
    for (int i = 0; i < n; i++) data.set(colors + i, madd(offset, data[colors + i], factor));
}

void Model::texture_matrix() // Words: 4 columns
{
    const Matrix m = matrix(at);
    at += 4;
    const int n = batch_count(data, "texture matrix", 1), t = base + data.integer(BATCH, X);
    for (int i = 0; i < n; i++) data.set(t + i, transform_point(m, data[t + i]));
}

// Marks the triangles that show their back: sets bit 15 of the index of their last corner.
// Bit 15 of the index's y says that this triangle of the strip runs the other way round.
void Model::hide_back_faces(float direction)
{
    const int n = batch_count(data, "hide back faces", 1), indices = base + data.integer(BATCH, Z);
    const auto corner = [&](int i) { const v4 p = data[CLIP + data.integer(indices + i, X)]; return blend(EE_Z, p, add(zero(), wwww(p))); };
    v4 a = corner(0), b = corner(1);
    bool negative = false; // no triangle ends at the first two corners
    for (int i = 0; i < n; i++) {
        if (i == 1) negative = sign_of(mul(zero(), all(direction)), 0);
        if (i >= 2) {
            const v4 c = corner(i);
            negative = sign_of(mul(sum_mixed(mul(cross(a, b), c)), all(direction)), 0);
            a = b;
            b = c;
        }
        const int other_way = data.integer(indices + i, Y);
        const int hidden = ((negative ? 0x807F : 0x7FFF) + other_way) & 0x8000;
        data.set_integer(indices + i, X, data.integer(indices + i, X) | hidden);
    }
}

// Shadow volumes: the color says whether a triangle shows its front (1) or its back (255, which adds -1).
void Model::shadow_colors()
{
    const v4 one = all(1.0f);
    Matrix m;
    if (data.integer(PART, Y) >= 0) {
        const Matrix object = matrix(OBJECT_TO_WORLD), screen = matrix(WORLD_TO_SCREEN);
        m = {transform(screen, object.x), transform(screen, object.y), transform(screen, object.z), transform(screen, object.w)};
    } else { // w of all columns is 1, so the last coordinate is x + y + z + w
        const v4 scale = data[CLIP_TO_SCREEN], offset = data[CLIP_TO_SCREEN + 1], unit = blend(EE_W, zero(), one);
        m = {blend(EE_X, unit, scale), blend(EE_Y, unit, scale), unit, blend(EE_X | EE_Y, unit, offset)};
    }
    const int n = batch_count(data, "shadow colors", 1), indices = base + data.integer(BATCH, Z), colors = base + data.integer(BATCH, Y);
    v4 last = zero(), edge = zero();
    for (int i = 0; i < n; i++) {
        const v4 p = transform(m, data[CLIP + data.integer(indices + i, X)]);
        // The graphics chip's grid of 1/16 pixel decides, so the place is rounded to it first.
        const v4 place = blend(EE_X | EE_Y, zero(), from_int4(to_int4(mul(p, divide(one, 0, p, 3)))));
        const v4 next = blend(EE_X | EE_Y, zero(), sub(place, last));
        const bool negative = msub_signs(mul(yzx(edge), zxy(next)), yzx(next), zxy(edge)) & 4;
        const int back = ((negative ? 32 + 0x7FFF : 0x7FFF) + data.integer(indices + i, Y)) & 0x8000;
        const v4 value = add(mul(all(back ? -1.0f : 0.0f), all(-254.0f)), one);
        data.set(colors + i, blend(EE_Y, mul(ee_vf0(), all(128.0f)), value));
        last = place;
        edge = next;
    }
}

void Model::copy_words(int start, int end) // the constants of a material, a camera or a part
{
    if (end <= start) stop("copy words", "end of the target", (uint32_t)end);
    for (int i = start; i < end; i++) data.set(i, data[at++]);
}

// ---------------------------------------------------------------- calculated texture coordinates

Matrix product(const Matrix &m, v4 x, v4 y, v4 z, v4 w) { return {transform(m, x), transform(m, y), transform(m, z), w}; }

// Texture coordinates = matrix times normal or position. The matrix is in the buffer or at a fixed place.
void Model::texture_from_matrix(int address, bool normals)
{
    const Matrix t = matrix(address);
    const int from = normals ? NORMAL_MATRIX : OBJECT_TO_WORLD;
    const Matrix m = product(t, data[from], data[from + 1], data[from + 2], normals ? t.w : transform(t, data[from + 3]));
    const int n = vertices("texture from matrix"), v = first(), source = v + (normals ? NORMALS : POSITIONS);
    for (int i = 0; i < n; i++) data.set_xyz(v + GENERATED + i, transform_point(m, data[source + i]));
}

// The same, added to the coordinates that are already there: (s t q) + (s' t' q') as fractions.
void Model::texture_combine(int address, bool normals)
{
    const Matrix t = matrix(address);
    const int from = normals ? NORMAL_MATRIX : OBJECT_TO_WORLD;
    const v4 offset = normals ? add(ee_vf0(), zero()) : data[from + 3];
    const Matrix m = product(t, data[from], data[from + 1], data[from + 2], transform(t, offset));
    const int n = vertices("combine texture coordinates"), v = first(), source = v + (normals ? NORMALS : POSITIONS);
    for (int i = 0; i < n; i++) {
        const v4 b = transform_point(m, data[source + i]), a = data[v + GENERATED + i];
        const v4 start = blend(EE_Z, mul(a, zzzz(b)), add(zero(), zero()));
        data.set_xyz(v + GENERATED + i, madd(start, b, zzzz(a)));
    }
}

// Coordinates for a picture of light: s = angle to a direction, t = angle to a place. Words: place, direction.
void Model::texture_shine()
{
    const v4 place = transform_point(matrix(WORLD_TO_OBJECT), data[at]);
    const v4 axis = turn(turning(WORLD_TO_OBJECT_TURN), data[at + 1]);
    at += 2;
    const int n = vertices("texture from light"), v = first();
    const v4 half = all(0.5f), middle = add(zero(), half);
    for (int i = 0; i < n; i++) {
        const v4 ray = sub(place, position(i)), direction = mul(ray, inverse_root(sum_ones(mul(ray, ray)), 0));
        const v4 b = mul(direction, normal(i));
        const v4 s = sum_plain(mul(axis, normal(i))), t = add(add(yyyy(b), xxxx(b)), zzzz(b));
        const v4 st = madd(middle, blend(EE_Y, s, t), half);
        data.set_xyz(v + GENERATED + i, blend(EE_Z, st, all(1.0f)));
    }
}

// ---------------------------------------------------------------- drawing

// A vertex in a packet: 4 words.
enum { FOG_WORD, TEXTURE_WORD, COLOR_WORD, PLACE_WORD, VERTEX_WORDS };

void Model::draw(bool generated)
{
    part = output.jacket && !generated ? output.jacket->next(data, data.integer(PART, W), data.integer(BATCH, W),
        base + data.integer(BATCH, Z), POSITIONS, matrix(OBJECT_TO_WORLD)) : Jacket::Part::other;
    const int tag_y = (int)bits_of(data[at++], Y);
    if (data.integer(PART, Y) < 0 || (output.moved && reaches_out())) draw_clipped(generated, tag_y);
    else draw_whole(generated, tag_y);
}

struct Screen {
    v4 scale, offset;
    template <class With = General> v4 place(v4 p) const { return With::madd(With::mul(scale, p), offset, wwww(p)); }
};

template <class With = General> v4 to_color(v4 v) { return With::at_most(With::at_least_zero(v), 255.0f); }
// Fog from 1 / w, 0 to 255.
template <class With = General> v4 fog_of(v4 fog, v4 q) { return to_color<With>(With::madd(With::mul(all(1.0f), zzzz(fog)), wwww(fog), q)); }

// A strip that needs no clipping.
void Model::draw_whole(bool generated, int tag_y)
{
    const int n = batch_count(data, "draw", 3), indices = base + data.integer(BATCH, Z);
    const int colors = base + data.integer(BATCH, Y), coordinates = base + data.integer(BATCH, X), packet = take_buffer();
    const Screen screen = {data[CLIP_TO_SCREEN], data[CLIP_TO_SCREEN + 1]};
    const v4 color_scale = data[COLOR_SCALE], ambient = data[AMBIENT], fog = data[FOG];
    const bool usual = ordinary(screen.scale, screen.offset, color_scale, ambient, zzzz(fog), wwww(fog));
    for (int i = 0; i < n; i++) {
        const int index = data.integer(indices + i, X), out = packet + 1 + VERTEX_WORDS * i;
        const v4 texture = xyz_of(generated ? data[GENERATED + index] : data[coordinates + i]);
        const v4 clip = dressed(data[CLIP + index], texture, index), sum = data[LIGHT + index], color = data[colors + i];
        const auto write = [&](auto with, v4 p) {
            using With = decltype(with);
            const v4 q = With::one_by_w(p), light = With::madd(With::mul(sum, color_scale), ambient, color_scale);
            const v4 place = to_int4(blend(EE_W, With::mul(p, q), fog_of<With>(fog, q)));
            data.set_w(out + FOG_WORD, place);
            data.set_xyz(out + TEXTURE_WORD, With::mul(texture, q));
            data.set(out + COLOR_WORD, to_int(to_color<With>(With::mul(color, light))));
            // Bit 15 of the index: do not draw the triangle that ends here
            data.set(out + PLACE_WORD, blend(EE_W, place, all(ee_float((uint32_t)index & 0xFFFFu))));
        };
        if (usual && ordinary(clip, sum, color, texture)) {
            const v4 p = screen.place<Ordinary>(clip);
            if (ordinary_divisor(p)) {
                write(Ordinary{}, p);
                continue;
            }
        }
        write(General{}, screen.place(clip));
    }
    data.set(packet, gif_tag(data[GIF_TAG], n | 0x8000, tag_y));
    swap_buffers(packet);
    kick(packet);
}

// Outside of the picture: bit 0 x > w, 1 x < -w, 2 y > w, 3 y < -w, 4 z > w, 5 z < -w.
// The unit compares the sizes as integers, with denormals as zero.
int outside(v4 p)
{
    const __m128i size = _mm_and_si128((__m128i)p, _mm_set1_epi32(0x7FFFFFFF));
    const __m128i normal = _mm_and_si128(size, _mm_cmpgt_epi32(size, _mm_set1_epi32(0x007FFFFF)));
    const int larger = _mm_movemask_ps((__m128)_mm_cmpgt_epi32(normal, _mm_shuffle_epi32(normal, 0xFF)));
    const int negative = _mm_movemask_ps((__m128)p);
    static const uint8_t apart[8] = {0, 1, 4, 5, 16, 17, 20, 21}; // bits 0 1 2 go to 0 2 4
    return apart[larger & ~negative & 7] | apart[larger & negative & 7] << 1;
}

// The console compares against |w|. Between steps a corner can pass behind the eye, where a point
// can be outside both sides of an axis at once. Use the signed planes for those corners only.
int clip_flags(v4 p, bool moved)
{
    if (!moved || p[W] > 0) return outside(p);
    int flags = 0;
    for (int lane = X; lane <= Z; ++lane) {
        if (p[lane] > p[W]) flags |= 1 << (2 * lane);
        if (p[lane] < -p[W]) flags |= 2 << (2 * lane);
    }
    return flags ? flags : 64; // The eye itself lies on all six planes. Send it to the clipper too.
}

// Only for Output::moved. A strip that is partly behind the camera and is not clipped lies across the whole picture.
bool Model::reaches_out() const
{
    const int n = batch_count(data, "draw", 3), indices = base + data.integer(BATCH, Z);
    for (int i = 0; i < n; i++)
        if (clip_flags(data[CLIP + (data.integer(indices + i, X) & 0x7FFF)], true)) return true;
    return false;
}

// A strip of which some triangles reach out of the picture. Those are left out of the strip and drawn one by one.
void Model::draw_clipped(bool generated, int tag_y)
{
    const int n = batch_count(data, "draw with clipping", 3), indices = base + data.integer(BATCH, Z);
    const int colors = base + data.integer(BATCH, Y), coordinates = base + data.integer(BATCH, X), packet = take_buffer();
    const Screen screen = {data[CLIP_TO_SCREEN], data[CLIP_TO_SCREEN + 1]};
    const v4 color_scale = data[COLOR_SCALE], ambient = data[AMBIENT], fog = data[FOG];
    data.set(packet, gif_tag(data[GIF_TAG], n | 0x8000, tag_y));

    const bool usual = ordinary(screen.scale, screen.offset, color_scale, ambient, zzzz(fog), wwww(fog));
    Corner corners[3] = {}; // the last three; corners[2] is the current one
    int flags[3] = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        const int raw = data.integer(indices + i, X), index = raw & 0x7FFF, out = packet + 1 + VERTEX_WORDS * i;
        const v4 st = generated ? data[GENERATED + index] : data[coordinates + i];
        const v4 p = dressed(data[CLIP + index], st, index), sum = data[LIGHT + index], own = data[colors + i];
        flags[2] = clip_flags(p, output.moved);
        const auto write = [&](auto with, v4 s) {
            using With = decltype(with);
            const v4 q = With::one_by_w(s), scaled = With::mul(own, color_scale);
            v4 color = With::madd(With::mul(ambient, scaled), sum, scaled);
            corners[2] = {p, color, blend(EE_W, st, all(2048.0f))};

            bool hidden = raw < 0; // bit 15
            if (!hidden && i >= 2 && (flags[0] || flags[1] || flags[2])) {
                hidden = true;
                corners[2].color = minimum(color, all(255.0f));
                if (!(flags[0] & flags[1] & flags[2])) { // not all three beyond the same side
                    const int outs = (flags[0] != 0) + (flags[1] != 0) + (flags[2] != 0);
                    const int link = generated ? 0x2720 / 8 : 0x24F8 / 8;
                    const int saved[10] = {n - i, out, raw, outs, flags[1] != 0, flags[2] != 0, 0x7FFF, link, at, return_address};
                    // Here and in the clipper the program copies some registers by adding 0. That is visible only for -0 and denormals.
                    const Corner cut[3] = {{corners[0].place, add(corners[0].color, zero()), add(corners[0].texture, zero())}, corners[1], corners[2]};
                    clip_triangle(cut, saved, fog);
                }
                // The test for this side is the last one, and the program has already begun to park its numbers there.
                else if ((flags[0] & flags[1] & flags[2]) == 1) data.set_integer(SAVED + 2, X, n - i);
            }
            color = With::at_least_zero(With::at_most(color, 255.0f));
            const v4 fogged = With::add(fog_of<With>(fog, q), all(hidden ? 2048.0f : 0.0f)); // 2048 * 16 = bit 15: do not draw
            const v4 place = to_int4(blend(EE_W, With::mul(s, q), fogged));
            data.set_xyz(out + TEXTURE_WORD, With::mul(xyz_of(st), q));
            data.set(out + COLOR_WORD, to_int(color));
            data.set(out + FOG_WORD, place);
            data.set(out + PLACE_WORD, place);
            corners[2].color = color;
        };
        const v4 s = usual && ordinary(p, sum, own, xyz_of(st)) ? screen.place<Ordinary>(p) : zero();
        if (ordinary_divisor(s)) write(Ordinary{}, s);
        else write(General{}, screen.place(p));
        corners[0] = corners[1];
        corners[1] = corners[2];
        flags[0] = flags[1];
        flags[1] = flags[2];
    }
    swap_buffers(packet);
    kick(packet);
}

// The six sides of the picture, in the order of the program.
struct Side { int lane; float w; int bit; };
constexpr Side sides[6] = {{Z, -1.0f, 32}, {Z, 1.0f, 16}, {X, -1.0f, 2}, {X, 1.0f, 1}, {Y, -1.0f, 8}, {Y, 1.0f, 4}};

// Where the line from a to b meets a side.
Corner meet(const Corner &a, const Corner &b, const Side &side)
{
    const v4 w = all(side.w);
    const v4 da = sub(a.place, mul(wwww(a.place), w)), db = sub(b.place, mul(wwww(b.place), w)); // signed distances
    const v4 ta = all(da[side.lane]), tb = all(db[side.lane]);
    const v4 part_a = absolute(ta), part_b = absolute(add(zero(), tb));
    const v4 scale = absolute(add(zero(), divide(all(1.0f), 0, sub(tb, ta), 0)));
    const auto mix = [&](v4 x, v4 y) { return mul(madd(mul(x, part_b), y, part_a), scale); };
    return {mix(a.place, b.place), add(mix(a.color, b.color), all(0.001f)), mix(a.texture, b.texture)};
}

// Cuts one triangle at all six sides and sends the rest as a packet of its own.
void Model::clip_triangle(const Corner corners[3], const int saved[10], v4 fog)
{
    // Numbers the program parks in memory. Nothing else reads them; they are here so that the memory is the same.
    for (int i = 0; i < 4; i++) data.set_integer(SAVED + 2, i, saved[i]);
    for (int i = 0; i < 4; i++) data.set_integer(SAVED + 1, i, saved[4 + i]);
    for (int i = 0; i < 2; i++) data.set_integer(SAVED, i, saved[8 + i]);

    const auto put = [&](int address, const Corner &c) { data.set(address, c.place); data.set(address + 1, c.color); data.set(address + 2, c.texture); };
    const auto get = [&](int address) { return Corner{data[address], data[address + 1], data[address + 2]}; };
    const v4 last_color = maximum(corners[2].color, zero());
    const bool one_color = data.integer(GIF_TAG, Y) & 1;
    int from = POLYGON_A, to = POLYGON_B, count = 3;
    for (int i = 0; i < 4; i++) { // the first corner is there twice, at both ends
        const Corner &c = corners[i % 3];
        put(from + 3 * i, {c.place, one_color || i == 2 ? last_color : c.color, c.texture});
    }
    for (const Side &side : sides) {
        int n = 0;
        for (int i = 0; i < count; i++) {
            Corner a = get(from + 3 * i);
            const Corner b = get(from + 3 * i + 3);
            if (i) { a.place = add(a.place, zero()); a.color = add(a.color, zero()); }
            a.texture = add(a.texture, zero());
            const bool a_out = clip_flags(a.place, output.moved) & side.bit, b_out = clip_flags(b.place, output.moved) & side.bit;
            if (!a_out) put(to + 3 * n++, a);
            if (a_out == b_out) continue;
            put(to + 3 * n++, meet(a, b, side));
            data.set_lanes(CLIPPED_PACKET, EE_Y | EE_Z | EE_W, data[GIF_TAG]);
        }
        if (n == 0) return;
        put(to + 3 * n, get(to));
        const int t = from;
        from = to;
        to = t;
        count = n;
    }

    data.set_integer(CLIPPED_PACKET, X, count | 0x8000);
    kick(BUFFERS); // an empty packet: waits until the last one has gone out
    const Screen screen = {data[CLIP_TO_SCREEN], data[CLIP_TO_SCREEN + 1]};
    for (int i = 0; i < count; i++) {
        const Corner c = get(from + 3 * i);
        if (output.moved && c.place[W] <= 0) return; // A corner at the eye, including a new intersection, cannot be projected.
        const int out = CLIPPED_PACKET + 1 + VERTEX_WORDS * i;
        const v4 p = screen.place(c.place), q = divide(all(1.0f), 0, p, 3);
        data.set_w(out + FOG_WORD, to_int4(fog_of(fog, q)));
        data.set(out + TEXTURE_WORD, blend(EE_XYZ, c.texture, mul(c.texture, q)));
        data.set(out + COLOR_WORD, to_int(c.color));
        data.set(out + PLACE_WORD, to_int4(mul(p, q)));
    }
    kick(CLIPPED_PACKET);
}

// ---------------------------------------------------------------- single pictures

// A picture that faces the camera. Words: color, place. Left out if any corner is outside of the drawing area.
void Model::sprite()
{
    const Matrix m = matrix(WORLD_TO_SCREEN);
    const v4 color = to_int(mul(data[at], data[COLOR_SCALE])), one = all(1.0f), fog = data[FOG], st = data[SPRITE_TEXTURE];
    const v4 right = transform(m, data[SPRITE_X]), up = transform(m, data[SPRITE_Y]), third = transform(m, data[SPRITE_Z]);
    const v4 at_place = data[at + 1], sum = turn(m, at_place), center = madd(sum, m.w, wwww(at_place));
    at += 2;
    if (madd_signs(sum, m.w, wwww(at_place)) & 8) return; // behind the camera

    const int packet = take_buffer();
    const float x[4] = {-0.5f, -0.5f, 0.5f, 0.5f}, y[4] = {-0.5f, 0.5f, 0.5f, -0.5f};
    const float s[4] = {st[0], st[0], st[2], st[2]}, t[4] = {st[1], st[3], st[3], st[1]};
    bool out_of_area = false;
    data.set(packet, data[GIF_TAG]);
    data.set_integer(packet, X, 4 | 0x8000);
    for (int i = 0; i < 4; i++) {
        const v4 p = madd(madd(madd(mul(right, all(x[i])), up, all(y[i])), third, zero()), center, one), q = divide(one, 0, p, 3);
        const v4 place = mul(p, q), result = to_int4(blend(EE_W, place, fog_of(fog, q)));
        const v4 from_middle = blend(EE_W, sub(place, all(2047.0f)), all(2047.0f));
        out_of_area |= outside(from_middle) & ~16; // too far away does not count
        const int out = packet + 1 + VERTEX_WORDS * i;
        data.set(out + COLOR_WORD, color);
        if (i == 3 && out_of_area) return; // the packet stays as it is and the next one takes its place
        data.set_w(out + FOG_WORD, result);
        // The program adds 0 to two of the four texture coordinates.
        const v4 sq = i >= 2 ? add(zero(), all(s[i])) : all(s[i]), tq = i == 1 || i == 2 ? add(zero(), all(t[i])) : all(t[i]);
        data.set_xyz(out + TEXTURE_WORD, mul(blend(EE_Y, blend(EE_Z, sq, one), tq), q));
        if (i == 0) data.set_xyz(out + PLACE_WORD, result);
        else data.set(out + PLACE_WORD, result);
    }
    swap_buffers(packet);
    kick(packet);
}

// A picture with four given corners. Words: color, 4 places.
void Model::quad()
{
    const Matrix m = matrix(WORLD_TO_SCREEN);
    const v4 color = to_int(data[at]), one = all(1.0f), fog = data[FOG];
    const float s[4] = {0, 0, 1, 1}, t[4] = {0, 1, 1, 0};
    const int packet = take_buffer();
    data.set(packet, data[GIF_TAG]);
    data.set_integer(packet, X, 4 | 0x8000);
    for (int i = 0; i < 4; i++) {
        const v4 p = transform(m, data[at + 1 + i]), q = divide(one, 0, p, 3), screen = mul(p, q);
        const v4 place = to_int4(blend(EE_W, screen, fog_of(fog, q)));
        // The game has only asked for it because all of it was in front of the camera.
        if (output.moved && (p[3] <= 0 || outside(blend(EE_W, sub(screen, all(2047.0f)), all(2047.0f))) & ~(16 | 32))) {
            at += 5;
            return;
        }
        const int out = packet + 1 + VERTEX_WORDS * i;
        data.set_w(out + FOG_WORD, place);
        data.set_xyz(out + TEXTURE_WORD, mul(v4{s[i], t[i], 1.0f, 0.0f}, q));
        data.set(out + COLOR_WORD, color);
        data.set_xyz(out + PLACE_WORD, place);
    }
    at += 5;
    swap_buffers(packet);
    kick(packet);
}

} // namespace

// ---------------------------------------------------------------- the list

// x of a command's word. The number is the address of its routine in the original program, divided by 8.
enum Command {
    END = 0, WAIT = 10, JUMP = 14, SEND = 17, TRANSFORM = 21, LIGHTS_PARALLEL = 57, LIGHTS_PARALLEL_SHINE = 102, SCALE_COLORS = 182,
    LIGHT_POINT = 200, LIGHT_POINT_SHINE = 264, CLEAR_LIGHT = 350, HIDE_BACK_FACES = 360, COPY = 400, LIGHT_CONE = 410, LIGHT_CONE_SHINE = 530,
    LIGHT_SKY = 700, LIGHT_NEAR = 740, TEXTURE_FROM_NORMAL = 800, TEXTURE_FROM_POSITION = 801, TEXTURE_SHINE = 845, TEXTURE_MATRIX = 905,
    COMBINE_FROM_NORMAL = 920, COMBINE_FROM_POSITION = 923, INFLATE = 970, DRAW = 988, DRAW_GENERATED = 990, PULL_FORWARD = 1580,
    STRETCH_AWAY = 1620, SHADOW_COLORS = 1680, SPRITE = 1810, QUAD = 1920
};

void vu1_model(Memory &memory, const Output &output, uint32_t top, bool single)
{
    Model m = {{memory}, output, (int)(top & 1023), (int)(top & 1023), single ? 0 : 5};
    for (int count = 0;; count++) {
        const int word = m.at++;
        const int command = m.data.integer(word, X), y = m.data.integer(word, Y), z = m.data.integer(word, Z);
        switch (command) {
        case END: return;
        case WAIT: m.kick(BUFFERS); break;
        case JUMP: m.at = y; break;
        case SEND: { const int packet = m.at; m.at += y; m.kick(packet); break; }
        case COPY: m.copy_words(z, y); break;
        case TRANSFORM: m.transform_vertices(); break;
        case LIGHTS_PARALLEL: m.lights_parallel(false); break;
        case LIGHTS_PARALLEL_SHINE: m.lights_parallel(true); break;
        case LIGHT_POINT: m.light_point(); break;
        case LIGHT_POINT_SHINE: m.light_point_shine(); break;
        case LIGHT_CONE: m.light_cone(); break;
        case LIGHT_CONE_SHINE: m.light_cone_shine(); break;
        case LIGHT_SKY: m.light_sky(); break;
        case LIGHT_NEAR: m.light_near(); break;
        case CLEAR_LIGHT: m.clear_light(); break;
        case SCALE_COLORS: m.scale_colors(); break;
        case HIDE_BACK_FACES: m.hide_back_faces(m.data[word][1]); break;
        case TEXTURE_MATRIX: m.texture_matrix(); break;
        case TEXTURE_FROM_NORMAL: m.texture_from_matrix(y, true); break;
        case TEXTURE_FROM_POSITION: m.texture_from_matrix(y, false); break;
        case COMBINE_FROM_NORMAL: m.texture_combine(y, true); break;
        case COMBINE_FROM_POSITION: m.texture_combine(y, false); break;
        case TEXTURE_SHINE: m.texture_shine(); break;
        case INFLATE: m.inflate(); break;
        case PULL_FORWARD: m.pull_forward(); break;
        case STRETCH_AWAY: m.stretch_away(); break;
        case SHADOW_COLORS: m.shadow_colors(); break;
        case SPRITE: m.sprite(); break;
        case QUAD: m.quad(); break;
        case DRAW: m.draw(false); break;
        case DRAW_GENERATED: m.draw(true); break;
        default: stop("vu1_model", "unknown command", (uint32_t)command);
        }
        if (single) return;
        if (count > 1024) stop("vu1_model", "the list does not end; last command", (uint32_t)command);
    }
}

} // namespace vu
