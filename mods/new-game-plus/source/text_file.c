#include "text_file.h"

/* Every offset in a row counts from the beginning of its own section. */
void text_page(struct Header *h, u32 part, u32 command, u32 text, u32 colour, u32 font)
{
    u8 *out = (u8 *)h;
    *(struct Pair *)(out + h->parts + part) = (struct Pair){3, command};
    struct Pair *cmd = (void *)(out + h->commands + command);
    cmd[0] = (struct Pair){4, colour};
    cmd[1] = (struct Pair){5, font};
    cmd[2] = (struct Pair){1, text};
}

int spoken_page(struct Header *h, u32 i, int font, const char *face, const char *tag, const char *words)
{
    if (!words || !*words) return 0;
    const char *parts[] = {face, tag, words};
    char *out = (char *)h + h->strings + i * spoken_bytes;
    unsigned n = 0;
    for (unsigned j = 0; j < COUNT(parts); ++j)
        for (const char *s = parts[j]; *s; ++s) {
            if (n == spoken_bytes - 1) return 0;
            out[n++] = *s;
        }
    out[n] = 0;
    text_page(h, i * 8, i * 24, i * spoken_bytes, 0, font);
    return 1;
}

/* The unused US greeting has no line breaks. Two other restored pages
 * run a little wide. Only replace spaces or a previous break, leaving
 * the command offsets, voice and timing in the player's copy intact.
 * The offsets are UTF-8 bytes after the voice tag (and its optional NUL).
 * The tank has one copy for each hero. */
void wrap_game_hint(u8 *data, s32 size)
{
    static const struct Breaks {
        const char *language, *tag;
        u32 length, first, second, join;
    } breaks[] = {
        {"us", "<tag stream%play%c_s07_02>", 89, 28, 59, 0},
        {"uk", "<tag stream%play%c_u07_01>", 39, 22, 0, 0},
        {"es", "<tag stream%play%phone_119>", 123, 71, 104, 77}
    };
    if (!data || size < (s32)sizeof(struct Header) || ae3_disc() == AE3_JP) return;
    const struct Header *h = (const void *)data;
    if (h->magic != 0x72312487 || h->strings < sizeof *h || h->strings >= (u32)size) return;
    const char *language = ae3_disc() == AE3_US ? "us" : func_00159C20();
    for (u32 k = 0; k < COUNT(breaks); ++k) {
        const struct Breaks *b = &breaks[k];
        if (!same(b->language, language)) continue;
        for (u32 i = h->strings; i < (u32)size; ++i) {
            u32 j = 0;
            while (i + j < (u32)size && b->tag[j] && data[i+j] == b->tag[j]) ++j;
            if (b->tag[j] || i + j == (u32)size) continue;
            u32 start = i + j;
            if (!data[start]) ++start;
            if ((u32)size - start <= b->length) continue;
            u8 *s = data + start;
            u32 n = 0;
            while (n < b->length && s[n]) ++n;
            if (n != b->length || s[n] || s[b->first] != ' ' ||
                (b->second && s[b->second] != ' ') || (b->join && s[b->join] != '\n')) continue;
            s[b->first] = '\n';
            if (b->second) s[b->second] = '\n';
            if (b->join) s[b->join] = ' ';
        }
    }
}
