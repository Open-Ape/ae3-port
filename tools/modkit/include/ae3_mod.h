/* The interface between the program code of a mod and ae3-port.
 *
 * AE3_INTERFACE is 0: it is on trial, and may still change. From 1 on nothing in here changes its meaning. What is better gets a new name, and the number
 * counts up.
 *
 * A mod is C or C++ without a library. The kit in tools/modkit makes it for a PC with 64-bit registers and pointers of 32 bits. It lives in the memory of
 * the game and calls the game's functions as the game itself does. It has no clock of the PC, no threads and no functions of Windows: whoever keeps to this
 * file gets a mod with which a start can be gone through again. What a mod remembers belongs into its own variables, into ae3_memory() or into the memory of
 * the game. */
#ifndef AE3_MOD_H
#define AE3_MOD_H
#include "common.h" /* of the decompilation: s32, u32, f32 ... */

#define AE3_INTERFACE 0

#ifdef __cplusplus
#define AE3_C extern "C"
#else
#define AE3_C extern
#endif
_Static_assert(sizeof(void *) == 4, "A mod is built by the kit in tools/modkit"); /* the word of C, because the C++ of the exact form is too old for its own */

/* ---- Functions of the game ------------------------------------------------------------------------------------------------
 *
 * AE3_WRAP(result, function, (arguments)) { ... }     goes around a function of the game: every call of it comes here instead, your own ones too.
 *                                                     AE3_NEXT(function)(...) calls what was there before, which is the mod below in the list, or the game.
 * AE3_REPLACE(result, function, (arguments)) { ... }  takes its place. There is nothing behind it. If two mods do that, the higher one in the list counts.
 * AE3_WRAP_IF_THERE(...)                              as AE3_WRAP, for a function that one of the versions does not have. There nothing is gone around.
 *
 * `function` is the name that the decompilation gives it, or func_ and its address in the American version, as func_0051E198. Its result and its arguments are
 * compared with the header files, if one of them declares it. A few functions are closed for mods, because the port does them itself: closed.txt of the kit.
 *
 * The kit makes a file in one of two forms. The usual one is plain code for this PC, the same for all versions of the game. In it only whole numbers, pointers
 * and f32 travel as in the game. A function that takes or gives a structure, an f64, 128 bits or `...` needs the exact form, also if a mod only calls it. That
 * one is made as the game itself is, with the arithmetic of the console, for each version anew. */
struct ae3_row { /* 16 bytes, in the section ae3_rows. runtime/mods/object.cpp reads it */
    s32 kind;    /* 1: goes around, 2: replaces */
    void *function, *own, *next;
};

#ifndef AE3_EXACT /* the usual form */
/* Behind a call the game reads the whole register, also if its source says bool or u8. A compiler for this PC fills only the lowest byte of it for those. So
 * the function of a mod gives back 64 bits. In C++ that needs no thought. In C the result of such a function has to be written as s64, and the compiler refuses
 * that if a header file has declared the function with its small result: then the file has to be C++. */
#ifdef __cplusplus
template <class type> struct ae3_register {
    s64 whole;
    ae3_register(type value) : whole(sizeof value == 4 ? (s32)value : (s64)value) {} /* 32 bits are extended with their sign, also those of a u32 */
};
template <class type, bool is_whole_number = __is_integral(type)> struct ae3_result { typedef type in_a_register; };
template <class type> struct ae3_result<type, true> { typedef ae3_register<type> in_a_register; };
#define AE3_WHOLE(result) ae3_result<result>::in_a_register
#define AE3_FILLS_ALL(result)
#else
#define AE3_WHOLE(result) \
    __typeof__(_Generic((result(*)(void))0, s32(*)(void): (s64)0, u32(*)(void): (s64)0, default: ((result(*)(void))0)()))
#define AE3_FILLS_ALL(result)                                                                                                  \
    _Static_assert(_Generic((result(*)(void))0, _Bool(*)(void): 0, char(*)(void): 0, s8(*)(void): 0, u8(*)(void): 0,           \
                            s16(*)(void): 0, u16(*)(void): 0, default: 1),                                                     \
                   "The game reads a whole register behind this function. Make this file C++, or write the result as s64");
#endif
#define AE3_ROW(kind, result, name, arguments, next)                                                    \
    __attribute__((used, section("ae3_rows"), aligned(4))) static const struct ae3_row ae3_row_##name = \
        {kind, (void *)name, (void *)ae3_own_##name, next};                                             \
    static AE3_WHOLE(result) ae3_own_##name arguments
#define AE3_WRAP(result, name, arguments)              \
    AE3_FILLS_ALL(result)                              \
    AE3_C result name arguments;                       \
    static AE3_WHOLE(result) ae3_own_##name arguments; \
    static result(*ae3_next_##name) arguments;         \
    AE3_ROW(1, result, name, arguments, (void *)&ae3_next_##name)
#define AE3_WRAP_IF_THERE(result, name, arguments)     \
    AE3_FILLS_ALL(result)                              \
    AE3_C result name arguments __attribute__((weak)); \
    static AE3_WHOLE(result) ae3_own_##name arguments; \
    static result(*ae3_next_##name) arguments;         \
    AE3_ROW(1, result, name, arguments, (void *)&ae3_next_##name)
#define AE3_REPLACE(result, name, arguments)           \
    AE3_FILLS_ALL(result)                              \
    AE3_C result name arguments;                       \
    static AE3_WHOLE(result) ae3_own_##name arguments; \
    AE3_ROW(2, result, name, arguments, 0)
#else /* the exact form: the function itself has the name of the game's. The kit reads the number and takes it out again */
#define AE3_ROW(kind, result, name, arguments) \
    AE3_C const s32 ae3_row_##name = kind;     \
    AE3_C result name arguments;               \
    result name arguments
#define AE3_WRAP(result, name, arguments)     \
    AE3_C result(*ae3_next_##name) arguments; \
    AE3_ROW(1, result, name, arguments)
#define AE3_REPLACE(result, name, arguments) AE3_ROW(2, result, name, arguments)
#define AE3_WRAP_IF_THERE(result, name, arguments) \
    AE3_C result(*ae3_next_##name) arguments;      \
    AE3_ROW(3, result, name, arguments)
#endif
#define AE3_NEXT(name) ae3_next_##name

/* ---- Moments --------------------------------------------------------------------------------------------------------------
 *
 * AE3_ON(moment, (arguments)) { ... }, once for each moment in a mod. They run on the thread of the game that has just done it, the lowest mod first.
 *
 * AE3_ON(start, (void))              once, before main(). The game has only made its own global objects. What it sets up itself is there from the first
 *                                    `step` on. Global objects of a mod in C++ are made earlier, before those of the game. While the game makes its own, it
 *                                    calls functions already: a function that goes around one of these can run before `start`
 * AE3_ON(step, (void))               before each step of the game
 * AE3_ON(input, (void))              the controllers have been read
 * AE3_ON(area, (const char *name))   an area has been set up: "seaside_a"
 * AE3_ON(before_picture, (void))     the game is about to draw a picture
 * AE3_ON(after_picture, (void))      it has drawn it
 * AE3_ON(loaded, (s32 slot))         a saved game has been taken over. In a new game, in the survival mode and behind a game over there is none, and only
 *                                    `area` comes
 * AE3_ON(saved, (s32 slot))          a saved game has been written */
#define AE3_ON(moment, arguments)              \
    AE3_C void ae3_on_##moment arguments;      \
    void ae3_on_##moment arguments

enum { AE3_US = 1, AE3_EU = 2, AE3_JP = 3 };
enum { AE3_ALWAYS = -1 }; /* a place for ae3_keep() that belongs to no saved game, and so to all three versions of the game */

/* ---- What the port does for a mod -----------------------------------------------------------------------------------------
 *
 * None of it costs the console any time. Everything answers at once. So a loop that waits for another ae3_field() never ends. */
#ifdef __cplusplus
extern "C" {
#endif

/* One line in the log, with the name of the mod in front. As printf, without %n and *; an s64 is a %lld in both forms, and a %ld only in the exact one. At most
 * 1,000 lines in one start, and 1,000 characters in each. */
void ae3_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
/* "I cannot work here": the game ends with this sentence, and the next start asks whether to leave this mod out. It does not come back. */
void ae3_give_up(const char *why) __attribute__((noreturn));

s32 ae3_interface(void); /* the highest AE3_INTERFACE that this port knows */
s32 ae3_disc(void);      /* AE3_US, AE3_EU or AE3_JP */
/* Television fields since the start, including pauses. The game runs at 59.94 pictures a second by default,
 * with 50 only on the European disc at fps = original. For elapsed game time, add up game_pictureTime
 * (D_00635488, seconds per step) in an update that stops when the game is paused. */
u32 ae3_field(void);
u32 ae3_random(void);    /* numbers that no one else gets: the same ones when a start is gone through again, others in every new start */
s32 ae3_is_on(const char *mod); /* 1 if the mod with this id runs too */

/* The settings of this mod, as the player has chosen them. They stay as they are for the whole start. A key that mod.json does not have gives 0, and a line
 * in the log. */
s32 ae3_setting(const char *key);                    /* tick: 0 or 1. choice: its place in mod.json, from 0 on. number: without its fraction */
f32 ae3_setting_number(const char *key);             /* the same with its fraction */
s32 ae3_setting_is(const char *key, const char *choice); /* 1 if the player has chosen this one, by its key */

/* The files in data/ of this mod, with / between folders. Reading takes as long as the disk of this PC needs, so it belongs into `start` or `area`. */
s32 ae3_file_size(const char *name);                               /* -1: there is no such file */
s32 ae3_file_read(const char *name, void *to, s32 from, s32 size); /* how many bytes it has read: fewer at the end, 0 without a file */

/* Whether the game can open this file in this start, wherever it comes from: the disc in the game, a mod, or the second disc of the player, for the files that
 * stand behind `from_disc` in mod.json. The path is that of the folder files, "stage/asia_c/area.luc", with the capitals that the disc has, and a packed file is
 * found without its .sz too. In the European version it has to be there in all five languages. 1 or 0, from `start` on. */
s32 ae3_has_file(const char *path);

/* Memory beside that of the console. It is zero, and nobody takes it back. `align`: a power of two. 0: there is no more. What goes to the graphics chip has to
 * lie in the memory of the game. */
void *ae3_memory(u32 size, u32 align);

/* More room for the game's drawing commands, in bytes for one picture. Ask for 1 byte to 8 MiB in start or later. Gives the room from the next picture on,
 * at least 0x170000 bytes, rounded up to a multiple of 128. The largest request counts for the whole run. Returns 0 if it cannot be met. */
s32 ae3_drawing_room(s32 bytes);

/* What this mod keeps between two starts: up to 64 KB for each saved game, and as much for AE3_ALWAYS. `where`: AE3_ALWAYS, or the slot that `loaded` and
 * `saved` give. The place to give it is `saved`: as soon as all mods have had it, what they gave for this slot and for AE3_ALWAYS goes to the disk. What was
 * given for another slot is forgotten then, and without a saved game everything is. */
s32 ae3_kept(s32 where, void *to, s32 size);          /* the size of what is on the disk, and as much of it as `to` has room for. 0: nothing */
void ae3_keep(s32 where, const void *from, s32 size); /* size 0: what is there goes. Too much, or another place: nothing changes, and the log gets a line */

#ifdef __cplusplus
}
#endif
#endif
