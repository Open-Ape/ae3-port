#include "ground.h"
#include "rest.h"

/* The profiles are loaded anew for each area. Set the numbers and add the copies in the table itself, before the
 * scripts run: the radar, the camera, the riders and the monkeys look there in different ways. */
extern void *func_001CEC08(void);                        /* ExdbMonkeyProfile_getTypeName */
extern char **func_00246F88(const char *, void *);       /* configPool_findTable */
extern struct Profile *func_0036D6F4(void *, const char *);             /* NameMap_find */
extern void func_0036D610(void *, const char *, const struct Profile *); /* NameMap_add */
static void *profiles(void)
{
    char **table = func_00246F88("monkeyprofile.exdb", func_001CEC08());
    return table && *table ? *table + 0x10 : NULL;
}
struct Profile *profile_of(const char *name)
{
    _Alignas(16) char key[32];
    name32(key, name);
    void *map = profiles();
    return map ? func_0036D6F4(map, key) : NULL;
}
static void prepare_profile(const struct Guest *m, const char *name)
{
    static struct Profile *copies[570][2];
    struct Profile *row = profile_of(name);
    if (row) {
        if (row->number == m->original) {
            row->number = m->number;
            if (m->alert_look > 0) row->alert_look = m->alert_look;
        }
        return;
    }
    const struct Profile *pattern = m->copy ? profile_of(m->copy) : NULL;
    if (!pattern) return;
    struct Profile **own = &copies[m->number][name != m->name];
    if (!*own) *own = ae3_memory(sizeof **own, 16);
    if (!*own) return;
    copy_bytes(*own, pattern, sizeof **own);
    name32((*own)->name, name);
    name32((*own)->process, m->process ? m->process : "default");
    if (m->body) name32((*own)->parts[0], m->body);
    name32((*own)->alternate, "EmptyStrings32");
    (*own)->number = m->number;
    if (m->alert_look > 0) (*own)->alert_look = m->alert_look;
    func_0036D610(profiles(), (*own)->name, *own);
}

/* Use the ordinary idle task between encounters. The two motions and timing
 * follow the camera operator in the meadow, including the walk between takes. */
void waiting_motions(const char *name, int number, const char *first, const char *second)
{
    struct Profile *row = profile_of(name);
    if (!row || row->number != number || !motion_exists(first) || !motion_exists(second)) return;
    name32(row->idle[0], first);
    name32(row->idle[1], second);
    row->interval_min = 1;
    row->interval_max = 4;
}

static int valid(const char *name, int number)
{
    const struct Profile *row = profile_of(name);
    if (!row || row->number != number) {
        ae3_log("The monkey profile %s is missing or has the wrong number.", name);
        return 0;
    }
    for (unsigned i = 0; i < COUNT(row->parts); ++i)
        if (row->parts[i][0] && !same(row->parts[i], "EmptyStrings32") && !model_exists(row->parts[i]))
            return 0;
    return 1;
}

static u8 made[570];
int area_makes_twice(const char *name)
{
    const char *area = func_00207F78();
    if (playable())
        EACH_IN(area, p)
            EACH_APE(m, *p)
                if (same(name, m->name))
                    return made[m->number]++ != 0;
    return 0;
}

void area_lines_for(const char *area, struct AreaLines *lines)
{
    for (unsigned i = 0; i < COUNT(made); ++i)
        made[i] = 0;
    rest_area_lines(area, lines);
    if (!playable()) {
        log_inactive_doors(area);
        return;
    }
    EACH_PLACE(i) {
        const struct Place *p = *i;
        if (!is_here(p, area)) continue;
        EACH_APE(m, p) {
            supply_missing_words();
            prepare_profile(m, m->name);
            if (m->alternate) prepare_profile(m, m->alternate);
        }
        int ok = !p->prepare || p->prepare();
        EACH_APE(m, p) {
            if (ok && !has_words(m->number)) {
                ae3_log("The words for monkey %d are missing.", m->number);
                ok = 0;
            }
            ok = ok && placed(m->name) && valid(m->name, m->number) &&
                 (!m->alternate || valid(m->alternate, m->number));
        }
        if (!ok)
            area_part_failed(p);
        else
            *area_part(lines) = (struct AreaPart){p->filter, p->after, p->id, p};
    }
    door_lines(area, lines);
}
