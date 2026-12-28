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
