// The programs of VU0. The game's own code loads registers, starts one with "vcallms" and reads registers back.
// Input and output are vf registers in ee_state. Registers that only hold steps of the calculation are not set;
// README.md lists what each function leaves behind.
#include "vu.h"
#include "vu_math.h"

namespace vu {
namespace {

ee_v4 (&vf)[32] = ee_state.vf;
Matrix registers(int first) { return {vf[first], vf[first + 1], vf[first + 2], vf[first + 3]}; }

// One bone's share of a vertex. The sums are added up over all bones of the vertex.
void add_influence(v4 &position, v4 &position_sum, v4 &normal, v4 &normal_sum)
{
    const v4 weight = xxxx(vf[3]), one = all(1.0f);
    position = mul(position, weight);
    normal = mul(normal, weight);
    const Matrix bone = registers(8);
    position_sum = madd(madd(madd(madd(mul(position_sum, one), bone.x, xxxx(position)), bone.y, yyyy(position)), bone.z, zzzz(position)),
        bone.w, wwww(position));
    const v4 turned = madd(madd(mul(vf[12], xxxx(normal)), vf[13], yyyy(normal)), vf[14], zzzz(normal));
    normal_sum = madd(turned, normal_sum, one);
}

// The box: matrix vf4-vf7, and in vf8-vf11 half of its three sides and its middle. Leaves them, transformed, in vf12-vf15.
struct Box {
    v4 x, y, z, middle;
    Box()
    {
        const Matrix m = registers(4);
        middle = vf[15] = transform(m, vf[11]);
        z = vf[14] = transform(m, vf[10]);
        y = vf[13] = transform(m, vf[9]);
        x = vf[12] = transform(m, vf[8]);
    }
    // Two corners at a time, +x and -x. Bits: outside of +x -x +y -y +z -z.
    void corners(int pair, int &plus, int &minus) const
    {
        const v4 one = all(1.0f), start = mul(middle, one);
        const v4 with_z = pair & 2 ? madd(start, z, one) : msub(start, z, one);
        const v4 edge = pair & 1 ? madd(with_z, y, one) : msub(with_z, y, one);
        const v4 a = madd(edge, x, one), b = msub(edge, x, one);
        plus = (int)(ee_vclip(0, a, a) & 63);
        minus = (int)(ee_vclip(0, b, b) & 63);
    }
};

} // namespace

// Four vectors, or two matrices, multiplied.
void vu0_transform_four()
{
    const Matrix m = registers(4);
    for (int i = 8; i < 12; i++) vf[i] = transform(m, vf[i]);
}

void vu0_skin() { add_influence(vf[4], vf[5], vf[6], vf[7]); }
void vu0_skin_other() { add_influence(vf[1], vf[2], vf[15], vf[16]); } // the same with other registers: the game alternates

// The matrix of a bone: vf8-vf11 = vf4-vf7 times vf8-vf11, and its three directions with length 1 in vf12-vf14.
void vu0_bone()
{
    vu0_transform_four();
    for (int i = 0; i < 3; i++) {
        const v4 v = vf[8 + i];
        const v4 q = inverse_root(sum_plain(mul(v, v)), 0);
        vf[12 + i] = blend(EE_XYZ, vf[12 + i], mul(v, q));
        ee_state.q = q[0];
    }
}

// vi2 = 0 if the box is completely in the picture. Otherwise the sides that its first corners outside are beyond.
void vu0_box_in_view()
{
    const Box box;
    int beyond = 0;
    for (int pair = 0; pair < 4 && !beyond; pair++) {
        int a, b;
        box.corners(pair, a, b);
        beyond = a | b;
    }
    ee_state.vi[2] = (uint32_t)beyond;
}

// vi2 = the sides that all eight corners are beyond. Not 0: nothing of the box can be seen.
void vu0_box_out_of_view()
{
    const Box box;
    int beyond = 63;
    for (int pair = 0; pair < 4 && beyond; pair++) {
        int a, b;
        box.corners(pair, a, b);
        beyond &= a & b;
    }
    ee_state.vi[2] = (uint32_t)beyond;
}

void vu0_call(uint32_t address)
{
    switch (address) {
    case 0x000: vu0_transform_four(); break;
    case 0x088: vu0_skin(); break;
    case 0x0F0: vu0_bone(); break;
    case 0x348: vu0_box_in_view(); break;
    case 0x4B0: vu0_box_out_of_view(); break;
    case 0xCD0: vu0_skin_other(); break;
    default: stop("vu0_call", "no program at this address", address);
    }
}

} // namespace vu
