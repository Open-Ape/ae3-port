/* The game passes over a mistake in a script without a word, and what a script prints goes nowhere. This mod writes both into the log.
   "python modkit try" switches it on beside a mod that brings a script. It never gets into a mod that you give to others. */
#include "ae3_mod.h"

enum { NIL = 0, NUMBER = 3, TEXT = 4 }; /* what lua_type says, as in lua.h of Lua 5.0 */

s32 lua_gettop(void *state);
s32 lua_type(void *state, int place);
const char *lua_tostring(void *state, int place);
s32 lua_toboolean(void *state, int place);
const char *lua_typename(void *state, int type);

static char line[1000];
static u32 told[32]; /* sums of the mistakes that stand in the log already */

/* Puts text behind the first `length` characters of the line. Returns how long that is now. */
static s32 add(s32 length, const char *text)
{
    while (*text && length < (s32)sizeof line - 1)
        line[length++] = *text++;
    line[length] = 0;
    return length;
}

/* Lua says [string "snow"]:6: what is wrong. Here that becomes: The script snow, line 6: what is wrong */
static void report(const char *message)
{
    static const char start[] = "[string \"";
    static u32 next;
    u32 sum = 0;
    s32 i, length = 0;

    for (i = 0; start[i] && message[i] == start[i]; i++)
        ;
    if (!start[i]) {
        length = add(0, "The script ");
        for (message += i; *message && *message != '"' && length < 200; message++)
            line[length++] = *message;
        while (*message == '"' || *message == ']' || *message == ':')
            message++;
        length = add(length, ", line ");
    }
    add(length, message);
    for (i = 0; line[i]; i++)
        sum = sum * 31 + line[i];
    for (i = 0; i < 32; i++)
        if (told[i] == sum)
            return; /* a script that runs in each step would fill the log with them */
    told[next++ % 32] = sum;
    ae3_log("%s", line);
}

/* Each script, and each function of one, runs through here. It lies on Lua's stack below its arguments, and after a mistake the reason lies there. If Lua could not
   even read the script, the reason lies in place of the function already. */
AE3_WRAP(s32, lua_pcall, (void *state, s32 arguments, s32 results, s32 handler))
{
    s32 wrong, is_reason = lua_type(state, -1 - arguments) == TEXT;

    if (is_reason)
        report(lua_tostring(state, -1 - arguments));
    wrong = AE3_NEXT(lua_pcall)(state, arguments, results, handler);
    if (wrong && !is_reason)
        report(lua_tostring(state, -1));
    return wrong;
}

/* print of the scripts */
AE3_WRAP(s32, script_print_0020D574, (void *state))
{
    s32 i, type, length = add(0, "print:"), count = lua_gettop(state);

    for (i = 1; i <= count; i++) {
        type = lua_type(state, i);
        length = add(length, " ");
        if (type == NUMBER || type == TEXT)
            length = add(length, lua_tostring(state, i));
        else if (type == 1)
            length = add(length, lua_toboolean(state, i) ? "true" : "false");
        else
            length = add(length, lua_typename(state, type));
    }
    ae3_log("%s", line);
    return AE3_NEXT(script_print_0020D574)(state);
}
