/* One function for each service of ae3_mod.h, which hands on what it gets. The test calls them as if they were functions of the game. */
#include "ae3_mod.h"

s32 loader_interface(void) { return ae3_interface(); }
s32 loader_disc(void) { return ae3_disc(); }
u32 loader_field(void) { return ae3_field(); }
u32 loader_random(void) { return ae3_random(); }
s32 loader_is_on(const char *mod) { return ae3_is_on(mod); }
s32 loader_setting(const char *key) { return ae3_setting(key); }
f32 loader_setting_number(const char *key) { return ae3_setting_number(key); }
s32 loader_setting_is(const char *key, const char *choice) { return ae3_setting_is(key, choice); }
s32 loader_file_size(const char *name) { return ae3_file_size(name); }
s32 loader_file_read(const char *name, void *to, s32 from, s32 size) { return ae3_file_read(name, to, from, size); }
s32 loader_has_file(const char *path) { return ae3_has_file(path); }
void *loader_memory(u32 size, u32 align) { return ae3_memory(size, align); }
s32 loader_drawing_room(s32 bytes) { return ae3_drawing_room(bytes); }
s32 loader_kept(s32 where, void *to, s32 size) { return ae3_kept(where, to, size); }
void loader_keep(s32 where, const void *from, s32 size) { ae3_keep(where, from, size); }
void loader_give_up(const char *why) { ae3_give_up(why); }

/* Every kind of argument, and more of each than fits into the registers. Lines that a compiler would refuse come from the test over the second function */
void loader_log(const char *word)
{
    ae3_log("%d %u %x %X %o %c %% %s %.2s", -5, 4000000000u, 0xBEEFu, 0xBEEFu, 8u, 'c', word, word);
    ae3_log("%lld %llu %llx", -5000000000ll, 5000000000ull, 0x123456789Aull);
    ae3_log("%hhd %hd %ld %5d|%-5d|%05d|%+d|% d|%#x", (signed char)-3, (short)-300, -70000l, 42, 42, 42, 42, 42, 255u);
    ae3_log("%f %.1f %e %g %8.3f|%.0f %a", 1.5, 2.26, 1500.0, 0.0001, 3.14159, 2.6, 1.0);
    ae3_log("%.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %.0f %d %.0f %d %d %d %d %d %s", 1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10, 11.0, 12, 13, 14, 15, 16, word);
    ae3_log("%p", (void *)0x00200000);
}

#pragma clang diagnostic ignored "-Wformat-nonliteral"
#pragma clang diagnostic ignored "-Wformat-security"
void loader_log_these(const char *format, s32 a, s32 b) { ae3_log(format, a, b); }
