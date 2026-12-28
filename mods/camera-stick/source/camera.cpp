#include "ae3_mod.h"

// Only the first player uses the new controls. Menus and recordings still see both original pads.
struct Vector { f32 x, y, z, w; };
struct alignas(16) Matrix { Vector x, y, z, w; };
struct Pad { u32 down, pressed; f32 leftX, leftY, x, y; };
struct Stick {
    s32 player, side;
    bool pushed, wasPushed, flag;
    u8 pad[5];
    Vector direction, previous, world, held;
    f32 length;
    bool turned, settled;
    s32 turns, clockwise;
    f32 time;
    bool changed;
    s32 changes;
    u8 tail[4];
};
struct Sticks { s32 port; u8 pad[12]; Stick left, right; };
struct Body {
    u8 beforeFacing[0xE0];
    Vector facing;
    u8 beforeSticks[0x41C - 0xF0];
    Sticks *sticks;
    u8 beforeControl[0x47D - 0x420];
    bool controlled;
    u8 beforeJump[0x82C - 0x47E];
    s32 jump;
    u8 beforeAction[0x840 - 0x830];
    s32 action;
};
struct Player { u8 pad[0x40]; Body *body; };
struct Angle { f32 time, duration; u8 pad[8]; f32 value, from, to; };
struct Camera {
    const void *table;
    u8 beforeName[12];
    char name[32];
    Vector eye, focus;
    u8 beforeFov[0x84 - 0x50];
    f32 fov;
    u8 beforeOwner[0x94 - 0x88];
    Player *owner;
    u8 beforeOrigin[0xB0 - 0x98];
    Vector origin, from, to;
    u8 beforeHeight[12];
    f32 height, fromHeight, toHeight;
    u8 beforeEyeOffset[0x110 - 0xF8];
    Vector eyeOffset;
    u8 beforeEyeLift[0x14C - 0x120];
    f32 eyeLift;
    u8 beforeFocusOffset[0x1D0 - 0x150];
    Vector focusOffset;
    u8 beforeFocusLift[0x20C - 0x1E0];
    f32 focusLift;
    u8 beforeAngles[0x220 - 0x210];
    Angle yaw, pitch;
    u8 beforeAnchor[0x420 - 0x258];
    bool anchored;
    u8 beforeTracks[15];
    Angle recenter, recovery;
    u8 beforeWall[0x4C8 - 0x468];
    bool blocked;
    u8 beforeDistance[0x4E0 - 0x4C9];
    f32 clearance;
};
struct Range { bool stick; f32 yaw, pitch, low, high; };
static_assert(sizeof(Stick) == 0x70 && __builtin_offsetof(Sticks, right) == 0x80);
static_assert(__builtin_offsetof(Camera, clearance) == 0x4E0 && __builtin_offsetof(Camera, yaw) == 0x220);
static_assert(__builtin_offsetof(Body, action) == 0x840 && __builtin_offsetof(Camera, recovery) == 0x44C);

AE3_C Pad D_006496F8; // pads_states[0]
AE3_C Sticks D_00649730; // stickInputs[0]
AE3_C const void **D_00635530; // sceneSwitch.current
AE3_C const u8 D_006ADE10[], D_006B19A8[], D_006B1958[]; // FieldScene, PlayerCamera and ScopeCamera tables
AE3_C u8 D_00635548; // the game has stopped this step
AE3_C f32 D_00635488; // game_pictureTime
AE3_C const char D_00709340[]; // reverse_vaxis_flag
AE3_C Camera *func_0020BA94(); // cameras_getCurrent
AE3_C u8 func_00207F84(); // stage_isSnakeGame
AE3_C u8 func_0037D360(); // trapSingle_isInDemo
AE3_C Camera *func_003216BC(); // playerCamera_find
AE3_C void *D_0064943C; // scene camera
AE3_C const Matrix *func_002540C0(void *); // SceneCamera_getMatrix
AE3_C Matrix *func_00359F44(Matrix *, const Matrix *); // Matrix_invert
AE3_C s32 func_00292DDC(); // costumeMenu_isOpen
AE3_C s32 func_002A1988(); // pauseMenu_isOpen
AE3_C void *func_002716BC(); // getGameValues
AE3_C s32 func_003713F8(void *, const char *); // Variables_getNumber
AE3_C f32 func_003320BC(Angle *, f32, f32, f32); // AngleTween_turn
AE3_C void func_0031CFA0(Camera *, bool); // PlayerCameraBase_setAnchored
AE3_C f32 func_0041EEF0(f32); // __ieee754_sqrtf

constexpr f32 pi = 3.14159265f;
enum : u32 {
    up = 4, down = 8, left = 16, right = 32, faces = 0x3C0,
    l1 = 0x400, l2 = 0x800, r1 = 0x2000, r2 = 0x4000, r3 = 0x8000
};
enum : s32 { actionHeld = 28, actionRide = 41, actionDress = 43 };
static bool modern, swing, delayed, never;
static f32 horizontal = 1, vertical = 1;

AE3_ON(start, (void))
{
    modern = ae3_setting_is("controls", "modern");
    horizontal = ae3_setting_number("horizontal") * (ae3_setting("reverse") ? -1 : 1);
    vertical = ae3_setting_number("vertical");
    swing = ae3_setting_is("gadget", "swing");
    delayed = ae3_setting_is("return", "delay");
    never = ae3_setting_is("return", "never");
}

// A room or boss may own the view while the player still owns the controls.
// The quick gadget reel only reads face buttons and leaves the hero free to act.
static Camera *playerView()
{
    if (!D_00635530 || *D_00635530 != D_006ADE10 || D_00635548 || func_00207F84() || func_0037D360())
        return nullptr;
    if (func_002A1988() || func_00292DDC())
        return nullptr;
    Camera *camera = func_0020BA94();
    if (!camera)
        return nullptr;
    if (camera->table != D_006B19A8 && camera->table != D_006B1958)
        camera = func_003216BC();
    if (!camera || !camera->owner)
        return nullptr;
    const Body *body = camera->owner->body;
    if (!body || body->controlled || body->sticks != &D_00649730 || D_00649730.port)
        return nullptr;
    if (body->action == actionHeld || body->action == actionDress)
        return nullptr;
    return camera;
}

static Camera *activeCamera()
{
    Camera *camera = playerView();
    return camera && camera == func_0020BA94() && camera->owner->body->action != actionRide ? camera : nullptr;
}

static bool aiming(const Camera *camera)
{
    // The radar's monkey_camera uses the same class as player_camera.
    return camera->table == D_006B1958 || camera->name[0] == 'm';
}

// Synthetic pushes need the same edges as real ones. The game's Stick_updateTurns always rereads the raw pad.
static void push(Stick &s, Vector direction, Vector world, bool pressed)
{
    s.previous = s.direction;
    s.direction = direction;
    s.world = world;
    s.wasPushed = s.pushed;
    s.pushed = pressed;
    s.length = pressed ? 1.0f : 0.0f;
    const bool held = s.held.x != 0 || s.held.z != 0;
    s.turned = pressed && held && s.held.x * direction.x + s.held.z * direction.z < 0;
    s.changed = s.turned || pressed != held;
    if (s.changed) {
        if (pressed) {
            s.clockwise = s.held.z * direction.x < s.held.x * direction.z;
            s.time = 0.5f;
        }
        s.held = direction;
        ++s.changes;
    }
    if (s.turned) {
        ++s.turns;
        s.settled = false;
    } else if ((s.time -= D_00635488) <= 0) {
        s.time = 0;
        s.turns = s.changes = 0;
        s.settled = true;
    }
    if (!pressed)
        s.flag = false;
}

static bool directed, looking, waitForRelease;

static bool useForLook()
{
    const Pad &pad = D_006496F8;
    return (pad.x || pad.y) && (!(pad.down & r2) || looking || waitForRelease);
}

static Vector flat(Vector v)
{
    const f32 length = func_0041EEF0(v.x * v.x + v.z * v.z);
    return length > 0.0001f ? Vector{v.x / length, 0, v.z / length, 0} : Vector{};
}

AE3_WRAP(void, func_0026F3B4, (Stick *stick)) // Stick_update
{
    if (!modern || stick != &D_00649730.right) {
        AE3_NEXT(func_0026F3B4)(stick);
        return;
    }
    Camera *camera = playerView();
    const Pad &pad = D_006496F8;
    const bool riding = camera && camera->owner->body->action == actionRide;
    if (!(pad.down & r2))
        waitForRelease = false;
    else if (riding)
        waitForRelease = true;
    if (!camera || riding || !(pad.down & r2) || waitForRelease) {
        directed = false;
        looking = camera && !riding && (pad.x || pad.y);
        if (camera && !riding)
            push(*stick, {}, {}, false);
        else
            AE3_NEXT(func_0026F3B4)(stick);
        return;
    }
    // A tilt carried across R2 keeps aiming until center. A fresh tilt after R2 belongs to the gadget.
    if (!pad.x && !pad.y)
        looking = false;
    if (!looking && (pad.x || pad.y)) {
        directed = true;
        AE3_NEXT(func_0026F3B4)(stick);
        return;
    }

    // After manual input, center really means release. In particular it must let go of the sling.
    if (!swing || directed) {
        push(*stick, {}, {}, false);
        return;
    }
    const Stick &walk = D_00649730.left;
    if (walk.length > 0) {
        push(*stick, walk.direction, walk.world, true);
        return;
    }
    // Stick_updateDirection uses these two axes of the rendered view, including during camera blends.
    Matrix local;
    func_00359F44(&local, func_002540C0(D_0064943C));
    const Vector side = flat(local.x), front = flat(local.z);
    const Vector face = camera->owner->body->facing;
    push(*stick, {side.x * face.x + side.z * face.z, 0,
                  -front.x * face.x - front.z * face.z, 0}, face, true);
}

AE3_WRAP(void, func_00343DD8, (Body *body)) // PlayerBody_readInput
{
    // The press buffer is written directly from the pad, independently of the held button query.
    const u32 pressed = D_006496F8.pressed;
    Camera *camera = modern && (pressed & (r1 | r2)) ? playerView() : nullptr;
    const bool ignore = camera && camera->owner->body == body && (aiming(camera) || !(pressed & r1));
    const s32 old = ignore ? body->jump : 0;
    AE3_NEXT(func_00343DD8)(body);
    if (ignore && body->jump == 4)
        body->jump = old > 0 ? old - 1 : 0;
}

AE3_WRAP(s32, func_003439A0, (Body *body, s32 query)) // PlayerBody_hasInput
{
    if (modern && query == 25 && (D_006496F8.pressed & (l1 | r3))) {
        // L1 zooms while aiming. R3 (query 23) turns the radar's camera back to the monkey in its place.
        Camera *camera = activeCamera();
        if (camera && camera->owner->body == body && aiming(camera))
            return camera->table == D_006B19A8 ? AE3_NEXT(func_003439A0)(body, 23) : 0;
    }
    const s32 answer = AE3_NEXT(func_003439A0)(body, query);
    if (!modern || !answer || (query != 0 && query != 9 && query != 27 && query != 29))
        return answer;
    if (query == 0 && !useForLook())
        return answer;
    Camera *camera = playerView();
    if (!camera || camera->owner->body != body)
        return answer;
    const Pad &pad = D_006496F8;
    if (query == 0)
        return 0; // Looking around resets the scope and idle timers.
    const bool scope = aiming(camera);
    if (query == 9)
        return !scope && (pad.down & r1);
    // L1 and R1 zoom while aiming. L2 still leaves the view. Keep the R1 + R2 costume chord (query 7).
    const u32 buttons = (query == 27 ? faces | l1 : 0) | l2 | r1;
    return (pad.pressed & (scope ? buttons & ~(l1 | r1) : buttons)) != 0;
}

AE3_WRAP(void, func_00339314, (void *sling)) // Slingshot_updateAimHelp
{
    // Let each nudge cancel a target and each release try again, just as with the left stick.
    if (!modern || !useForLook() || !activeCamera()) {
        AE3_NEXT(func_00339314)(sling);
        return;
    }
    const Pad &pad = D_006496F8;
    const f32 tilt = func_0041EEF0(pad.x * pad.x + pad.y * pad.y);
    f32 &length = D_00649730.left.length;
    const f32 saved = length;
    if (tilt > length)
        length = tilt;
    AE3_NEXT(func_00339314)(sling);
    length = saved;
}

AE3_WRAP(void, func_002B20C0, (void *picture)) // RadarPicture_update
{
    // The small display alone reads raw axes. Give it the same input that runs the radar.
    Camera *camera = modern ? playerView() : nullptr;
    if (!camera || camera->owner->body->action == actionRide) {
        AE3_NEXT(func_002B20C0)(picture);
        return;
    }
    Pad &pad = D_006496F8;
    const Stick &stick = D_00649730.right;
    const f32 x = pad.x, y = pad.y;
    pad.x = stick.direction.x * stick.length;
    pad.y = stick.direction.z * stick.length;
    AE3_NEXT(func_002B20C0)(picture);
    pad.x = x;
    pad.y = y;
}

AE3_WRAP(void, func_0031D05C, (Camera *camera)) // PlayerCameraBase_zoomByStick
{
    if (!modern || activeCamera() != camera || !aiming(camera)) {
        AE3_NEXT(func_0031D05C)(camera);
        return;
    }
    // Let the original zoom enforce its limits and permissions. Nobody else sees this temporary axis.
    f32 &axis = D_00649730.right.direction.z;
    const f32 saved = axis;
    axis = ((D_006496F8.down & l1) != 0) - ((D_006496F8.down & r1) != 0);
    AE3_NEXT(func_0031D05C)(camera);
    axis = saved;
}

static f32 curve(f32 v)
{
    return v * (0.3f + 0.7f * __builtin_fabsf(v));
}

// A turn is in radians, already scaled for elapsed time. A recorded mouse turn can enter here too.
static void turn(Camera &camera, const Range &limits, f32 yaw, f32 pitch)
{
    if (yaw)
        func_003320BC(&camera.yaw, yaw / D_00635488, -pi, pi);
    if (pitch) {
        if (func_003713F8(func_002716BC(), D_00709340))
            pitch = -pitch;
        func_003320BC(&camera.pitch, pitch / D_00635488, limits.low, limits.high);
    }
}

static Camera *orbit, *held;
static f32 remaining;

AE3_ON(input, (void))
{
    if (!modern)
        return;
    orbit = nullptr;
    if (held && held != activeCamera()) {
        held = nullptr;
        remaining = 0;
    }
}

AE3_WRAP(s32, func_0031D0E4, (Camera *camera, Range *range)) // PlayerCameraBase_turnByPad
{
    if ((!modern && horizontal == 1 && vertical == 1) || camera != func_0020BA94() || playerView() != camera)
        return AE3_NEXT(func_0031D0E4)(camera, range);
    Range rates = *range;
    rates.yaw *= horizontal;
    rates.pitch *= vertical;
    const Pad &pad = D_006496F8;
    // Boat and tank keep both sticks but use the same directional buttons to turn the camera.
    if (!modern || camera->owner->body->action == actionRide)
        return AE3_NEXT(func_0031D0E4)(camera, &rates);
    const bool look = useForLook();
    if (look)
        rates.stick = false;
    const s32 moved = AE3_NEXT(func_0031D0E4)(camera, &rates);

    // The d-pad wins on its own axis. At full tilt the stick turns the view through 180 and 120 degrees per second.
    const bool scope = aiming(camera);
    const f32 scale = D_00635488 * (scope ? camera->fov / 60.0f : 1.0f);
    const f32 yaw = look && !(pad.down & (left | right)) ? -curve(pad.x) * horizontal * pi * scale : 0;
    const f32 pitch = look && !(pad.down & (up | down)) ? curve(pad.y) * vertical * (2 * pi / 3) * scale : 0;
    if (yaw || pitch)
        turn(*camera, rates, yaw, pitch);
    const bool manual = moved || yaw || pitch;
    if (!scope) {
        if (manual) {
            // An unfinished L1 turn would overwrite the new yaw in updateGoals.
            camera->recenter.time = camera->recenter.duration;
            camera->recovery.time = camera->recovery.duration;
            orbit = camera;
            held = delayed ? camera : nullptr;
            remaining = delayed ? 1.5f : 0;
        } else if (never || (held == camera && remaining > 0)) {
            if (!camera->anchored)
                func_0031CFA0(camera, true);
            if (delayed) {
                remaining -= D_00635488;
                if (remaining <= 0)
                    held = nullptr;
            }
        }
    }
    return manual;
}

// From the point that the game's own ray starts at to the eye, both camera offsets included.
static Vector sight(const Camera &c)
{
    const f32 x = c.origin.x + c.eyeOffset.x - c.focus.x - c.focusOffset.x;
    const f32 y = c.height + c.eyeLift - c.focus.y - c.focusLift;
    const f32 z = c.origin.z + c.eyeOffset.z - c.focus.z - c.focusOffset.z;
    return {x, y, z, func_0041EEF0(x * x + y * y + z * z)};
}

static void comeCloser(Camera &c, const Vector &now, f32 by)
{
    by /= now.w;
    c.eye.x = c.origin.x = c.from.x = c.to.x = c.origin.x - now.x * by;
    c.eye.z = c.origin.z = c.from.z = c.to.z = c.origin.z - now.z * by;
    c.eye.y -= now.y * by;
    c.height = c.fromHeight = c.toHeight = c.height - now.y * by;
}

static f32 behind, sinceWall = 1;

// Turning quickly, a wall can come closer faster than the game's two units per step. Follow it exactly. Only a wall
// for which the game went in counts, its ray also measures those that the camera may look through. The game itself
// never jumps closer than 15 units to the hero.
static void followWall(Camera &c, f32 before, f32 moved)
{
    const Vector now = sight(c);
    if (!c.blocked) {
        // Past the edge of a wall the game hurries back out, often only to meet the next one.
        behind = 0;
        sinceWall += D_00635488;
        const f32 tooFar = now.w - before - 120 * D_00635488;
        if (sinceWall < 0.3f && tooFar > 0)
            comeCloser(c, now, tooFar);
        return;
    }
    sinceWall = 0;
    f32 pull = now.w - (c.clearance > 15 ? c.clearance : 15);
    if (now.w >= before || pull <= 0) {
        behind = 0;
        return;
    }
    if (pull > 2 + 1.5f * moved) {
        // More than a slanting wall changes in one step, so it is an edge. Let a pole or a tree trunk pass for a
        // moment instead of jumping in and out, then come in softly.
        behind += D_00635488;
        if (behind < 0.055f)
            return;
        pull *= 0.4f;
    }
    comeCloser(c, now, pull);
}

AE3_WRAP(void, func_0031FA24, (Camera *camera)) // PlayerCamera_updateEye
{
    const bool turning = orbit == camera;
    f32 before = 0, moved = 0;
    if (turning) {
        orbit = nullptr;
        // The goal already includes both turns and their limits. Put the old eye on that ray at its old distance.
        // The game still computes the radial step, runs the wall trace and applies the water and ground rules.
        // Trace in the same space as the game's wall test. In low rooms the two offsets differ.
        const Vector at{camera->focus.x + camera->focusOffset.x - camera->eyeOffset.x,
                        camera->focus.y + camera->focusLift - camera->eyeLift,
                        camera->focus.z + camera->focusOffset.z - camera->eyeOffset.z, 0};
        const f32 x = camera->origin.x - at.x, y = camera->height - at.y, z = camera->origin.z - at.z;
        const f32 dx = camera->to.x - at.x, dy = camera->toHeight - at.y, dz = camera->to.z - at.z;
        const f32 length = dx * dx + dy * dy + dz * dz;
        if (length > 0.01f) {
            const f32 fraction = func_0041EEF0((x * x + y * y + z * z) / length);
            const f32 sideX = dx * fraction - x, sideY = dy * fraction - y, sideZ = dz * fraction - z;
            moved = func_0041EEF0(sideX * sideX + sideY * sideY + sideZ * sideZ);
            camera->origin.x = camera->from.x = at.x + dx * fraction;
            camera->origin.z = camera->from.z = at.z + dz * fraction;
            camera->height = camera->fromHeight = at.y + dy * fraction;
        }
        before = sight(*camera).w;
    }
    AE3_NEXT(func_0031FA24)(camera);
    if (turning)
        followWall(*camera, before, moved);
}
