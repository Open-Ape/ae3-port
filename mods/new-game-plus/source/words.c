#include "text_file.h"

extern u8 func_0024F7E4(void *, const char *path, s32 *size); /* FileReaderImpl_getFileSize */

struct Word { int id; char key[32]; const char *value[7]; };
static const struct Word words[] = {
#include "words.h"
};

static int language(void)
{
    if (ae3_disc() == AE3_JP) return 5;
    if (ae3_disc() == AE3_US) return 0;
    const char *code = func_00159C20();
    const char *names[] = {"uk", "de", "es", "fr", "it"};
    for (unsigned i = 0; i < COUNT(names); ++i)
        if (code && code[0] == names[i][0] && code[1] == names[i][1])
            return i == 0 ? 6 : i;
    return 0;
}

/* The American game can take the names and notes of the monkeys from the European disc (monkey_text in ae3-port.ini).
 * Nobody tells a mod. But the names of the forest have another size on the disc in each language, and to ask for a size
 * reads nothing. Zero: American. */
static int borrowed(void)
{
    static const short sizes[] = {0, 286, 279, 277, 292, 0, 273}; /* German, Spanish, French, Italian, and English */
    static int lang = -1;
    if (lang < 0) {
        s32 size = 0;
        lang = 0;
        if (ae3_disc() == AE3_US && func_0024F7E4(0, "debug/us/stage/woods_a/monkeytext.bin.sz", &size))
            for (unsigned i = 1; i < COUNT(sizes); ++i)
                if (size && size == sizes[i]) lang = i;
        if (lang) ae3_log("The names of the monkeys come from the European disc (list %d).", lang);
    }
    return lang;
}

static const struct Header blank = {.magic = 0x72312487, .entries = 48, .parts = 48, .commands = 48, .strings = 48};

static u32 align16(u32 n) { return (n + 15) & ~15u; }

/* Each section uses offsets relative to its own beginning. Appending preserves
 * every original command, including multi-part text. The game relocates the
 * header in place, so keep separate storage for area and book. */
static u32 join(u8 *out, const u8 *data, u32 bytes, const struct Word **add, unsigned count)
{
    const struct Header *h = (const struct Header *)data;
    if (!data || !bytes) {
        h = &blank;
        data = (const u8 *)h;
        bytes = sizeof blank;
    }
    if (bytes < sizeof *h || h->magic != blank.magic || h->entries != 48 || h->count > 4096 ||
        h->entries + h->count * sizeof(struct Key) > h->parts || h->parts > h->commands ||
        h->commands > h->strings || h->strings > bytes)
        return 0;
    struct Header *new = (struct Header *)out;
    *new = blank;
    new->count = h->count + count;
    new->parts = align16(new->entries + new->count * sizeof(struct Key));
    u32 p = h->commands - h->parts, c = h->strings - h->commands, s = bytes - h->strings;
    new->commands = align16(new->parts + p + count * 8);
    new->strings = align16(new->commands + c + count * 24);
    struct Key *keys = (struct Key *)(out + new->entries);
    copy_bytes(keys, data + h->entries, h->count * sizeof *keys);
    copy_bytes(out + new->parts, data + h->parts, p);
    copy_bytes(out + new->commands, data + h->commands, c);
    copy_bytes(out + new->strings, data + h->strings, s);
    int lang = borrowed() ? borrowed() : language(), european = ae3_disc() == AE3_EU || borrowed();
    for (unsigned i = 0; i < count; ++i) {
        struct Key *key = &keys[h->count + i];
        name32(key->name, add[i]->key);
        key->count = 1;
        key->parts = p;
        text_page(new, p, c, s, european ? 0x80808080u : 0xffffffu, european ? 8 : ae3_disc() == AE3_JP ? 9 : 11);
        const char *v = add[i]->value[lang];
        do { out[new->strings + s++] = *v; } while (*v++);
        p += 8;
        c += 24;
    }
    return align16(new->strings + s);
}

static int supplied, joined;  /* this area has its texts, and ours are among them */
void prepare_words(void) { supplied = joined = 0; }

AE3_WRAP(void, func_001E825C, (const u8 *file, s32 size, const char *name, s32 owner)) /* text_addFile */
{
    /* The fortune teller, the films and two of the games take the texts of the whole book under the name of an area's. */
    enum { of_area, of_book, of_whole };
    int kind = same(name, "monkeybook2") ? of_book : owner == 2 ? of_whole : of_area;
    if ((kind == of_book || same(name, "monkeytext")) && playable()) {
        if (kind == of_area) supplied = 1;
        const struct Word *add[COUNT(words)];
        unsigned count = 0;
        const char *area = func_00207F78();
        for (unsigned i = 0; i < COUNT(words); ++i) {
            const struct Place *p;
            if (by_number(words[i].id, &p) && (kind != of_area || same(area, p->area)) && discovered(p))
                add[count++] = &words[i];
        }
        if (count) {
            static u8 *files[3];
            u32 max = kind == of_area ? 16000 : 180000;
            u8 **out = &files[kind];
            if (!*out) *out = ae3_memory(max + COUNT(words) * 208 + 64, 16);
            u32 bytes = *out && (u32)size <= max ? join(*out, file, size, add, count) : 0;
            if (bytes) {
                file = *out;
                size = bytes;
                joined |= kind == of_area;
            } else ae3_log("Could not add names to %s.", name);
        }
    }
    AE3_NEXT(func_001E825C)(file, size, name, owner);
}

/* Only the English placeholder is present for the European hall. On the
 * other four settings, and in an area of another disc without its texts,
 * textFiles_add silently skips the missing file. */
void supply_missing_words(void)
{
    if (!supplied) {
        static const _Alignas(16) char name[32] = "monkeytext";
        /* If joining fails, the game relocates this header in place until the area ends. */
        static _Alignas(16) struct Header empty;
        empty = blank;
        func_001E825C((u8 *)&empty, sizeof empty, name, 1);
    }
}

int has_words(int number)
{
    for (unsigned i = 0; joined && i < COUNT(words); ++i)
        if (words[i].id == number)
            return 1;
    return 0;
}

/* The words of recordings that the disc has without any (tools/subtitles.txt). A number above 0 is a take of the phone. */
struct Caption { int number; const char *text[7]; };
static const struct Caption captions[] = {
#include "call_captions.h"
};
const char *caption(int number)
{
    static const u8 column[] = {0, 2, 3, 4, 5, 6, 1}; /* of language(): British English comes second there */
    for (unsigned i = 0; i < COUNT(captions); ++i)
        if (captions[i].number == number)
            return captions[i].text[column[language()]];
    return NULL;
}
