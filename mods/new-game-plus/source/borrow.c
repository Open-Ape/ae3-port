#include "borrow.h"

extern s32 func_00252BC4(void *, void *, const char *, const char *); /* FileReader_listDirectory */
extern void func_0024DA28(void *);                                    /* FileList_construct */
extern void func_0024DAC0(void *);                                    /* FileList_destruct */
extern void *func_0024DC84(void *, const char *);                     /* FileList_findData */
extern s32 func_0024DC9C(void *, const char *);                       /* FileList_findSize */
extern void func_0026DD4C(void *, void *);                           /* PackageReader_construct */
extern void func_0026DDC8(void *);                                   /* PackageReader_destruct */
extern void func_0026DF50(void *);                                   /* PackageReader_addResources */
extern void func_0026DF68(void *);                                   /* PackageReader_removeResources */

/* In this order they take what is free. In the tank's field a short room costs the phone, never the tank. */
extern const struct Source fishing_raft; /* door_asia_a.c */
static const struct Source *const sources[] = {&dress, &dance, &film_crew, &audience_clothes, &plates, &tank_vehicle, &tank_gate, &charger_crank,
                                              &blue_phone, &hero_wheel, &hero_crank,
                                              &captain_signal, &pirate_blade, &director, &shovel, &fishing_raft,
                                              &twins_light, &twins_goods, &bath_machine, &factory_machine};
struct Loan { void *package, *kept; u32 bytes; };
static struct Loan loans[COUNT(sources)];

int can_borrow(const struct Source *source) { return func_00252B54(func_00252E1C(), source->path); }
int is_borrowed(const struct Source *source)
{
    for (unsigned i = 0; i < COUNT(sources); ++i)
        if (sources[i] == source)
            return loans[i].package != NULL;
    return 0;
}

static void without(const struct Source *source)
{
    ae3_log("Could not borrow %s.", source->path);
    area_part_failed(source->needs);
}

void *file_in(const char *directory, const char *suffix, const char *file, s32 *size)
{
    void *list;
    func_0024DA28(&list);
    func_00252BC4(func_00252E1C(), &list, directory, suffix);
    void *data = func_0024DC84(&list, file);
    *size = func_0024DC9C(&list, file);
    func_0024DAC0(&list);
    return data;
}

struct Header { u32 magic, table, count, reserved; };
struct Entry { u32 name, type, data, size; };

/* extract keeps the parts in request order. The scene loader, unlike
 * PackageReader_addResources, needs the contents of a cts entry. */
const void *borrowed_part(const struct Source *source, const char *type, u32 size)
{
    for (unsigned i = 0; i < COUNT(sources); ++i) {
        if (sources[i] != source || !loans[i].package) continue;
        const u8 *package = loans[i].package;
        const struct Header *h = (const void *)package;
        const struct Entry *entries = (const void *)(package + h->table);
        for (u32 j = 0; j < source->count; ++j)
            if (entries[j].size == size && same(source->parts[j].type, type))
                return package + entries[j].data;
    }
    return NULL;
}

static int matches(const char *base, u32 offset, u32 end, const char *name)
{
    if (offset < sizeof(struct Header))
        return 0;
    while (offset < end && base[offset++] == *name) {
        if (!*name++)
            return 1;
    }
    return *name == '*' && !name[1];
}

/* Keep the source string table. Every offset in a package is relative to its start. New names stand behind the table of entries. */
static void *extract(const struct Source *source, const char *base, u32 size, u32 *length)
{
    const struct Header *h = (const void *)base;
    if (size < sizeof *h || h->magic != 0x004B4350 || h->table < sizeof *h || h->table > 32768 ||
        h->table % 16 || h->table > size || h->count < source->count || h->count > (size - h->table) / sizeof(struct Entry))
        return NULL;
    const struct Entry *table = (const void *)(base + h->table);
    const struct Entry *selected[COUNT(source->parts)] = {0};
    u32 bytes = h->table + source->count * sizeof(struct Entry);
    for (u32 i = 0; i < source->count; ++i) {
        const struct Part *part = source->parts + i;
        for (u32 j = 0; j < h->count; ++j) {
            const struct Entry *e = table + j;
            if (matches(base, e->name, h->table, part->name) && matches(base, e->type, h->table, part->type)) {
                if (selected[i] && selected[i]->size == e->size && matches(base, selected[i]->type, h->table, base + e->type))
                    continue;        /* some packages have the same picture twice */
                if (selected[i] || (part->size && e->size != part->size) || e->data % 16 ||
                    e->data < h->table + h->count * sizeof *e || e->data > size || e->size > size - e->data)
                    return NULL;
                selected[i] = e;
            }
        }
        if (!selected[i])
            return NULL;
        bytes += ((selected[i]->size + 15) & ~15u) + (part->as ? 32 : 0);
    }
    char *out = func_0036ED64(bytes);
    if (!out) return NULL;
    *length = bytes;
    __builtin_memcpy(out, base, h->table);
    ((struct Header *)out)->count = source->count;
    struct Entry *entries = (void *)(out + h->table);
    u32 cursor = h->table + source->count * sizeof *entries;
    for (u32 i = 0; i < source->count; ++i) {
        const struct Entry *e = selected[i];
        entries[i] = *e;
        if (source->parts[i].as) {
            name32(out + cursor, source->parts[i].as);
            entries[i].name = cursor;
            cursor += 32;
        }
        entries[i].data = cursor;
        __builtin_memcpy(out + cursor, base + e->data, e->size);
        cursor += (e->size + 15) & ~15u;
    }
    return out;
}

static void *load(void *reader, const struct Source *s, struct Loan *loan)
{
    s32 need = loan->kept ? (s32)loan->bytes : s->space;
    if (func_0036EED0() < need) return NULL;
    if (loan->kept) {
        void *out = func_0036ED64(loan->bytes);
        if (out) __builtin_memcpy(out, loan->kept, loan->bytes);
        return out;
    }
    s32 size;
    if (!func_00252B54(reader, s->path) || file_in(s->directory, "pck", s->file, &size)) return NULL;
    func_00252B3C(reader, s->path, func_00252C18(reader), 0);
    void *data = file_in(s->directory, "pck", s->file, &size);
    if (!data) return NULL;
    void *out = size > 0 && size < s->space ? extract(s, data, (u32)size, &loan->bytes) : NULL;
    func_00252B8C(reader, s->unpacked);
    if (!out) return NULL;
    /* Move to the space just vacated so the largest free block stays whole. */
    void *front = func_0036ED64(loan->bytes);
    if (front && front < out) {
        __builtin_memcpy(front, out, loan->bytes);
        func_0036EDE8(out);
        out = front;
    } else if (front) func_0036EDE8(front);
    /* Registration writes addresses into the working copy. */
    if (s->keep && (loan->kept = ae3_memory(loan->bytes, 16)))
        __builtin_memcpy(loan->kept, out, loan->bytes);
    return out;
}

static void resources(void *package, int add)
{
    void *part;
    func_0026DD4C(&part, package);
    if (add) func_0026DF50(&part);
    else func_0026DF68(&part);
    func_0026DDC8(&part);
}

AE3_WRAP(s32, func_00252B70, (void *reader, const char *directory, void *allocator, s32 later)) /* FileReader_loadDirectory */
{
    static const char stage[] = "/stage/";
    unsigned n = 0;
    while (directory && stage[n] && directory[n] == stage[n]) ++n;
    if (n == sizeof stage - 1 && !later && playable()) {
        for (unsigned i = 0; i < COUNT(sources); ++i) {
            const struct Source *s = sources[i];
            if (loans[i].package || !s->wanted(directory + n) || (s->there && s->there())) continue;
            loans[i].package = load(reader, s, &loans[i]);
            if (loans[i].package) resources(loans[i].package, 1);
            else without(s);
        }
    }
    return AE3_NEXT(func_00252B70)(reader, directory, allocator, later);
}

void give_back(const struct Source *source)
{
    for (unsigned i = 0; i < COUNT(sources); ++i) {
        if (sources[i] != source || !loans[i].package) continue;
        resources(loans[i].package, 0);
        func_0036EDE8(loans[i].package);
        loans[i].package = NULL;
    }
}

AE3_WRAP(void, func_00255838, (void)) /* stageFiles_free */
{
    AE3_NEXT(func_00255838)();
    for (unsigned i = 0; i < COUNT(sources); ++i)
        if (loans[i].package) give_back(sources[i]);
}
