#ifndef NGP_TEXT_FILE_H
#define NGP_TEXT_FILE_H
#include "ground.h"

/* Rebuild the offsets on every load. The game relocates the header in place. */
struct Header {
    u32 magic, count, entries, live_entries, parts, live_parts;
    u32 commands, live_commands, strings, live_strings, unused[2];
};
struct Key { char name[32]; u32 count, parts; };
struct Pair { u32 type, value; };
enum { spoken_bytes = 320 };
#define TEXT_HEADER(type, n) (struct Header){.magic = 0x72312487, .count = (n), .entries = __builtin_offsetof(type, key), \
    .parts = __builtin_offsetof(type, part), .commands = __builtin_offsetof(type, cmd), .strings = __builtin_offsetof(type, text)}

void text_page(struct Header *h, u32 part, u32 command, u32 text, u32 colour, u32 font);
int spoken_page(struct Header *h, u32 i, int font, const char *face, const char *tag, const char *words);
void wrap_game_hint(u8 *data, s32 size); /* only on a private copy, before registration */
#endif
