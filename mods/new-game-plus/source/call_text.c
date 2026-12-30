/* The words of the call in this area, as a file of texts of our own beside the area's. Each page has one recording, and only the
 * player turns it: then the game ends the voice. So a line can never stand over another sentence. */
#include "calls.h"
#include "borrow.h"

#include "text_file.h"
static _Alignas(16) struct Packet {
    struct Header header;
    struct Key key[2];               /* for Kei and for Yumi */
    struct Pair part[2][CALL_PAGES];
    struct Pair cmd[2][CALL_PAGES][3];
    char text[2][CALL_PAGES][spoken_bytes];
} packet;
static _Alignas(16) char finished[4096]; /* the texts of the other area. The longest are 3312 bytes */
static _Alignas(16) char keys[2][32];
static const void *written;              /* one of the two, until the game has it */
static s32 length;
static int added;

static char *append(char *to, const char *end, const char *s)
{
    while (to < end && *s) *to++ = *s++;
    return to;
}

/* The Japanese disc has the two sentences about the ninja a second time, with the name that the finished game gives him. */
static int recording(int take)
{
    if (ae3_disc() == AE3_JP && (take == 131 || take == 133))
        return take == 131 ? 240 : 241;
    return take;
}

static int page(int girl, int i, int take, const char *face)
{
    if (take < 1 || take > 999) return 0;
    const char *words = caption(take);
    take = recording(take);
    char tag[] = "<tag stream%play%phone_000>";
    tag[23] += take / 100;
    tag[24] += take / 10 % 10;
    tag[25] += take % 10;
    return spoken_page(&packet.header, girl * CALL_PAGES + i, ae3_disc() == AE3_EU ? 8 : 11, face, tag, words);
}

static void join(char *to, u32 room, const char *a, const char *b, const char *c, const char *d)
{
    const char *end = to + room - 1;
    *append(append(append(append(to, end, a), end, b), end, c), end, d) = 0;
}

static int has_key(const char *key)
{
    const u32 *head = (const u32 *)finished;
    if (length < (s32)sizeof packet.header || head[0] != 0x72312487 || head[2] > (u32)length ||
        head[1] > (length - head[2]) / sizeof(struct Key)) return 0;
    const struct Key *k = (const void *)(finished + head[2]);
    for (u32 i = 0; i < head[1]; ++i)
        if (same(k[i].name, key)) return 1;
    return 0;
}

/* The words of a finished call, with their colours and the picture of the controller, as they stand on the player's own disc. It is one
 * small file, which is read at once and given back. */
static int fetch(const struct Call *c)
{
    const char *code = ae3_disc() == AE3_EU ? func_00159C20() : "";
    char folder[48], name[16], path[80];
    join(folder, sizeof folder, "/stage/", c->from, "", "");
    join(name, sizeof name, "text", *code ? "_" : "", code, "");
    join(path, sizeof path, folder, "/", name, ".bin");
    void *reader = func_00252E1C();
    length = 0;
    if (!func_00252B54(reader, path)) return 0;
    func_00252B3C(reader, path, func_00252C18(reader), 0);
    s32 size = 0;
    const void *data = file_in(folder, "bin", name, &size);
    if (data && size > 0 && size <= (s32)sizeof finished) {
        copy_bytes(finished, data, size);
        length = size;
    }
    func_00252B8C(reader, path);
    if (!has_key(keys[0]) || !has_key(keys[1])) return 0;
    wrap_game_hint((u8 *)finished, length);
    written = finished;
    return 1;
}

const char *call_key(int girl) { return keys[girl != 0]; }

int call_text(const struct Call *c)
{
    written = NULL;
    for (int g = 0; g < 2; ++g) {
        char key[32];
        join(key, sizeof key, g ? "g_" : "b_", c->text ? c->text : "ngp_call", "", "");
        name32(keys[g], key);
    }
    if (c->text) return fetch(c);
    packet.header = TEXT_HEADER(struct Packet, 2);
    for (int g = 0; g < 2; ++g) {
        struct Key *k = &packet.key[g];
        name32(k->name, keys[g]);
        k->parts = g * sizeof packet.part[0];
        k->count = 0;
        for (int i = 0; i < CALL_PAGES && c->pages[i].boy; ++i) {
            int twin = c->pages[i].girl != 0;
            int turns = !i || twin != (c->pages[i - 1].girl != 0);
            if (!page(g, i, g && twin ? c->pages[i].girl : c->pages[i].boy,
                      !turns ? "" : !twin ? "<face left>" : g ? "<face right_b>" : "<face right_g>")) return 0;
            ++k->count;
        }
    }
    written = &packet;
    length = sizeof packet;
    return 1;
}

/* text_addFile does not take a second file under one name. So ours has its own, and the window of a call is led there. */
static const _Alignas(16) char file[32] = "ngp_calls";
void call_text_add(void)
{
    if (written) func_001E825C(written, length, file, 2);
    added = written != NULL;
    written = NULL;
}
void call_text_remove(void)
{
    if (added) func_001E8380(file);
    added = 0;
}
int call_text_ready(const char *key) { return added && func_001E85CC(file, key); }

/* call_window.c asks */
const char *call_text_file(const char *from, const char *key)
{
    return added && same(from, "area") && (same(key, keys[0]) || same(key, keys[1])) ? file : from;
}
