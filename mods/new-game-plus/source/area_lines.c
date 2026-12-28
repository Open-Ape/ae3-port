/* The game thread builds one area at a time. The Lua state belongs to area_runSetupScripts (00203F9C).
 * By the time the port announces the area it has already closed that state. */
#include "ground.h"

typedef struct lua_State Lua;
struct Buffer { const char *text; u32 size; };
typedef const char *Reader(Lua *, struct Buffer *, u32 *);
extern Reader func_005B9950;                                                 /* LuaScript_readBuffer */
extern s32 func_003E6838(Lua *, Reader *, struct Buffer *, const char *);     /* lua_load */
extern s32 func_003E66A0(Lua *, s32, s32, s32);                              /* lua_pcall */
extern s32 func_003E5718(Lua *);                                             /* lua_gettop */
extern s32 func_003E58F0(Lua *, s32);                                        /* lua_type */
extern void func_003E5730(Lua *, s32);                                       /* lua_settop */
extern void func_003E58B0(Lua *, s32);                                       /* lua_pushvalue */
extern void func_003E5F90(Lua *, const char *);                              /* lua_pushstring */
extern void func_003E6190(Lua *, s32);                                       /* lua_pushboolean */
extern const char *func_003E5C70(Lua *, s32);                                /* lua_tostring */
extern s32 func_003E5A60(Lua *, s32, s32);                                  /* lua_rawequal */
extern s32 func_003E5C20(Lua *, s32);                                        /* lua_toboolean */
extern void func_003E6478(Lua *, s32);                                       /* lua_rawset */
extern void func_003E6228(Lua *, s32);                                       /* lua_rawget */
int model_exists(const char *name);                                          /* points.c */

enum { registry = -10000, globals = -10001, table = 5 };
static struct AreaLines *pending;     /* until the area's script is found */
static struct AreaLines *filtering;   /* while it runs */
static const struct AreaPart *adding; /* while the lines of this part run */
static Lua *state;

/* ground-b: pass the name as data, even if it contains quotes. Leave any
 * Lua error for failed() to report against this part. */
int area_flag(const char *name)
{
    if (!filtering) return 0;
    func_003E5F90(state, "area_set_flag");
    func_003E6228(state, globals);
    func_003E5F90(state, name);
    func_003E6190(state, 1);
    return func_003E66A0(state, 2, 0, 0) == 0;
}

/* A name in the registry for each text: f or a, and the number of the part */
static const char *key(char kind, unsigned part)
{
    static char name[] = "ngp-ground.f00";
    name[11] = kind;
    name[12] = '0' + part / 10;
    name[13] = '0' + part % 10;
    return name;
}

static int load(Lua *lua, const char *text)
{
    struct Buffer buffer = {text, 0};
    while (text[buffer.size])
        ++buffer.size;
    return func_003E6838(lua, func_005B9950, &buffer, func_00207F78()) == 0;
}

/* Everything of this part ends here. The other parts and the game go on. */
static void failed(Lua *lua, int top, struct AreaPart *part)
{
    const char *error = func_003E5C70(lua, -1);
    if (!error) error = "Lua returned an error.";
    if (part->id < 0)
        ae3_log("In %s the extra scenery failed. %s", func_00207F78(), error);
    else
        ae3_log("In %s the extra lines of place %d failed. %s", func_00207F78(), part->id, error);
    func_003E5730(lua, top);
    part->filter = part->after = NULL;
    area_part_failed(part->owner);
}

/* A setting of the call that is being made, or zero. The text stays valid as long as the settings hold it. */
static const char *setting(Lua *lua, const char *name)
{
    int top = func_003E5718(lua);
    if (top < 2 || func_003E58F0(lua, 2) != table) return NULL;
    func_003E5F90(lua, name);
    func_003E6228(lua, 2);
    const char *value = func_003E5C70(lua, -1);
    func_003E5730(lua, top);
    return value;
}

/* The game follows a null pointer for a model that the area does not have. */
static int has_models(Lua *lua)
{
    static const char *const names[] = {"model_name", "base_model_name"};
    for (unsigned i = 0; i < sizeof names / sizeof *names; ++i) {
        const char *model = setting(lua, names[i]);
        if (model && model[0] && !model_exists(model))
            return 0;
    }
    return 1;
}

/* Intercept the binding itself. Controllers have extra arguments, which Lua 5.0 without unpack cannot forward directly. */
AE3_WRAP(s32, func_0021498C, (Lua *lua)) /* script_new_ent */
{
    if (filtering && state == lua) {
        int top = func_003E5718(lua);
        for (unsigned i = 0; !adding && i < filtering->count; ++i) {
            struct AreaPart *part = &filtering->part[i];
            if (!part->filter)
                continue;
            func_003E5F90(lua, key('f', i));
            func_003E6228(lua, registry);
            func_003E58B0(lua, 1);
            func_003E58B0(lua, 2);
            if (func_003E66A0(lua, 2, 1, 0)) {
                failed(lua, top, part);
                continue;
            }
            int keep = func_003E5C20(lua, -1);
            func_003E5730(lua, top);
            if (!keep)
                return 0;
        }
        if (adding && !has_models(lua))
            return 0;
    }
    /* Always, because another mod can bring back the same monkey behind the script. Whoever comes first has made it. */
    const char *name = setting(lua, "name"), *kind = func_003E5C70(lua, 1);
    if (name && kind && same(kind, "Monkey") && area_makes_twice(name))
        return 0;
    return AE3_NEXT(func_0021498C)(lua);
}

/* LuaScript_callWithTable (0036CE20) has a void declaration but leaves a register live.
 * Bracket it at the caller and its protected call, whose return types are explicit. */
AE3_WRAP(s32, func_00203F9C, (void)) /* area_runSetupScripts */
{
    static struct AreaLines lines;
    lines.count = 0;
    area_lines_for(func_00207F78(), &lines);
    if (!lines.count)
        return AE3_NEXT(func_00203F9C)();

    pending = &lines;
    s32 result = AE3_NEXT(func_00203F9C)();
    if (pending)
        for (unsigned i = 0; i < lines.count; ++i)
            area_part_failed(lines.part[i].owner);
    pending = NULL;
    return result;
}

AE3_WRAP(const char *, func_0036CCC0, (Lua *lua, s32 args, s32 results)) /* LuaScript_pcall */
{
    if (!pending || args != 1 || results || func_003E5718(lua) != 2)
        return AE3_NEXT(func_0036CCC0)(lua, args, results);

    /* setupArea and its argument are already on the stack. Leave both in place until the game's call. */
    func_003E5F90(lua, "setupArea");
    func_003E6228(lua, globals);
    int setup = func_003E5A60(lua, 1, -1);
    func_003E5730(lua, 2);
    if (!setup)
        return AE3_NEXT(func_0036CCC0)(lua, args, results);

    struct AreaLines *lines = filtering = pending;
    pending = NULL;
    state = lua;
    /* Check both texts of a part first: half of an owner is worse than none. */
    for (unsigned i = 0; i < lines->count; ++i) {
        struct AreaPart *part = &lines->part[i];
        if (part->after) {
            func_003E5F90(lua, key('a', i));
            if (!load(lua, part->after)) {
                failed(lua, 2, part);
                continue;
            }
            func_003E6478(lua, registry);
        }
        if (part->owner && !at_start(part->owner)) {
            failed(lua, 2, part);
            continue;
        }
        if (part->filter) {
            func_003E5F90(lua, key('f', i));
            if (!load(lua, part->filter) || func_003E66A0(lua, 0, 1, 0)) {
                failed(lua, 2, part);
                continue;
            }
            func_003E6478(lua, registry);
        }
    }
    const char *result = AE3_NEXT(func_0036CCC0)(lua, args, results);
    int top = func_003E5718(lua);
    for (unsigned i = 0; i < lines->count; ++i) {
        struct AreaPart *part = &lines->part[i];
        if (result) {
            area_part_failed(part->owner);
        } else if (part->after) {
            func_003E5F90(lua, key('a', i));
            func_003E6228(lua, registry);
            adding = part;
            s32 error = func_003E66A0(lua, 0, 0, 0);
            adding = NULL;
            if (error)
                failed(lua, top, part);
        }
    }
    filtering = NULL;
    return result;
}
