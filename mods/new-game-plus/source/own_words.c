#include "own_words.h"
#include "borrow.h"

/* The files that are there now, known by the address of their name. Only those are taken away: asked for one that never came,
 * the game still builds a name in its small memory, and with nothing chosen this mod must not leave a trace. */
static const char *there[4];
static int find(const char *file)
{
    for (unsigned i = 0; i < COUNT(there); ++i)
        if (there[i] == file) return i;
    return -1;
}

/* Keep the US words after the voice tag. Europe supplies the voice and
 * gesture too, sometimes as a separate string, but needs our subtitles. */
static const char *station_take(char out[80], const char *take)
{
    char name[] = "text_uk";
    if (ae3_disc() == AE3_US) name[4] = 0;
    else {
        const char *code = func_00159C20();
        name[5] = code[0];
        name[6] = code[1];
    }
    s32 size;
    const char *data = file_in("/stage/travel_a", "bin", name, &size);
    if (!data || size < (s32)sizeof(struct Header)) return 0;
    const struct Header *h = (const void *)data;
    if (h->magic != 0x72312487 || h->strings >= (u32)size) return 0;
    char tag[] = "<tag stream%play%........>";
    copy_bytes(tag + sizeof tag - 10, take, 8);
    for (u32 i = h->strings; i + sizeof tag <= (u32)size; ++i) {
        u32 j = 0;
        while (tag[j] && tag[j] == data[i+j]) ++j;
        if (tag[j]) continue;
        u32 n = 0;
        do {
            do {
                if (n == 79 || i >= (u32)size || !data[i]) return 0;
                out[n++] = data[i++];
            } while (out[n-1] != '>');
        } while (i < (u32)size && data[i] == '<');
        out[n] = 0;
        for (u32 end = i; end < (u32)size; ++end)
            if (!data[end]) return data + i;
        return NULL;
    }
    return 0;
}

int own_words(struct OwnWords *w, const char *file, const char *key, const struct OwnPage *pages, int count)
{
    if (count < 1 || count > (int)COUNT(w->part)) return 0;
    w->header = TEXT_HEADER(struct OwnWords, 1);
    name32(w->key.name, key);
    w->key.count = count;
    w->key.parts = 0;
    for (int i = 0; i < count; ++i) {
        char tags[80];
        const char *line = pages[i].tags;
        const char *words = caption(pages[i].caption);
        if (pages[i].caption < 0) {
            const char *original = station_take(tags, line);
            if (!original) return 0;
            if (ae3_disc() == AE3_US) words = original;
            line = tags;
        }
        if (!spoken_page(&w->header, i, 11, "", line, words)) return 0;
    }
    if (same(key, "c_s07")) wrap_game_hint((u8 *)w, sizeof *w);
    int at = find(file) < 0 ? find(NULL) : find(file);
    if (at < 0) return 0;
    there[at] = file;
    func_001E825C((const u8 *)w, sizeof *w, file, 2);
    return 1;
}

void own_words_go(const char *file)
{
    int at = find(file);
    if (at < 0) return;
    there[at] = NULL;
    func_001E8380(file);
}
