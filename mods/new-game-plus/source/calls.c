/* Blue phones like the finished ones: silent until the hero strikes them, and then as often as they are struck. And a call that
 * needs no phone. The rows are in call_sites.c, the words in call_text.c, the borrowed model in call_model.c. */
#include "calls.h"

extern void *func_003813EC(const void *settings); /* PersonalPhoneEntity_create */
extern void func_00255B34(void);                 /* stageFiles_endPreload: the neighbour area that is read ahead */
extern void *func_002A1AE0(const void *names);   /* phone_create: the picture of a call */
extern void func_0053AA40(void *talk);           /* Phone_update */
extern void *func_0053AEDC(void);                /* phone_getTextWindows */
extern f32 func_0038BB7C(void *, s32, f32);      /* WindowManager_setTextOpacity */
extern void func_0053AD80(void *talk);           /* Phone_delete, which also closes it */
extern void func_00207F90(void *event);          /* stageCommand_beginModelEvent */
extern const u8 D_006B5D28[];                    /* PersonalPhoneEvent_vtable */
extern const f32 D_006999E4;                     /* phones open when the hero is as near as this */
extern const struct Place calls;

enum { ROOM_FOR_A_CALL = 900000 };               /* the pictures of a call alone are 811152 bytes */
static const struct Call *offer;                 /* of this area */
static u8 *phone;                                /* It opens and closes until the area deletes it. */
static struct { const void *vtable; u8 other[0x8c]; void *talk; } alone; /* without a phone: what one has at 0x400 */
static f32 wait;                                 /* seconds until that may try again */
static _Alignas(16) char names[4][32];

/* What is said once in a story. A game over takes it back with everything else. */
static int was_heard(int once) { return once && heard(once - 1); }
static void now_heard(int once) { if (once) hear(once - 1); }

int near(const f32 *at, f32 x, f32 y, f32 z, f32 range)
{
    x -= at[0];
    y -= at[1];
    z -= at[2];
    return x * x + y * y + z * z < range * range;
}

int call_is_for(const struct Call *c, const char *area)
{
    return playable() && is_here(c->place, area) && !was_heard(c->once) && (!c->now || c->now());
}

/* The last step before an area is played. Its script has run, its texts and its own phones are there. */
void calls_open(const char *area) /* hooks.c */
{
    offer = NULL;
    phone = NULL;
    wait = 0;
    for (const struct Call *c = call_sites; c->place && !offer; ++c)
        if (call_is_for(c, area))
            offer = c;
    if (!offer)
        return;
    int speaks = (!offer->at || (placed(offer->at) && call_has_model())) && call_text(offer);
    name32(names[0], "ngp_call");
    name32(names[1], offer->at ? offer->at : "");
    name32(names[2], speaks ? call_key(*(s32 *)D_00649910 == 1) : "");
    name32(names[3], "transmitter");
    if (offer->at && speaks)
        phone = func_003813EC(names);
    if (offer->at ? !phone : !speaks) {
        ae3_log("The call in %s is left out.", area);
        offer = NULL;
        return;
    }
    call_text_add();
}

static void end_alone(void)
{
    if (alone.talk)
        func_0053AD80(alone.talk);
    alone.talk = NULL;
}

void calls_close(void) /* hooks.c: before the texts and the objects of the area go */
{
    end_alone();
    call_text_remove();
    offer = NULL;
    phone = NULL;
}

/* The hero lives, the stage has no command, nobody else speaks, and there is room. A call gives up the neighbour area anyway. */
static int can_begin(void)
{
    if (*(f32 *)(D_00649910 + 8) <= 0 || *func_004D60D0() || (u8)func_0035E55C(0) || !call_text_ready(names[2]))
        return 0;
    if (func_0036EED0() < ROOM_FOR_A_CALL)
        func_00255B34();
    return func_0036EED0() >= ROOM_FOR_A_CALL;
}

/* The one difference to a finished blue phone: struck, it waits until it can speak. Whoever walks away has not called. */
AE3_WRAP(void, func_005F103C, (u8 *self)) /* PersonalPhoneEntity_updateTransmitter */
{
    s32 *state = (s32 *)(self + 0x160);
    if (self == phone && *state == 6 && !can_begin()) {
        const u8 *hero = func_00221644();
        const f32 *home = (const f32 *)(self + 0x540);
        if (!hero || !near((const f32 *)(hero + 0x30), home[0], home[1], home[2], D_006999E4)) {
            self[0x168] = 0;
            *state = 2;
        }
        return;
    }
    AE3_NEXT(func_005F103C)(self);
}

/* From the moment a call is asked for until it is over. A phone that nobody talks through leaves the state 7 by itself. */
int call_is_on(void) { return alone.talk || (phone && *(const s32 *)(phone + 0x160) == 7); }

AE3_WRAP(void, func_004DD63C, (u8 *objects)) /* EntityTable_update: each step, all objects of the area */
{
    AE3_NEXT(func_004DD63C)(objects);
    if (!offer || offer->at || !all_running(objects))
        return; /* a call, a film, a menu or a catch holds some of them */
    wait -= D_00635488;
    if (wait > 0)
        return;
    const u8 *hero = func_00221644();
    if (alone.talk) {
        end_alone(); /* the stage had something else to do */
        wait = 1;
    } else if (hero && !was_heard(offer->once) && offer->begins((const f32 *)(hero + 0x30)) && hero_walks(hero) && can_begin()) {
        alone.vtable = D_006B5D28;
        alone.talk = func_002A1AE0(names);
        if (!alone.talk) {
            ae3_log("The call in %s is left out.", func_00207F78());
            offer = NULL;
            return;
        }
        func_00207F90(&alone);
        wait = 1;
    }
}

/* Phone_update drops the layout before the last letters are drawn.
 * On our automatic calls only, let Phone_close release it on the next
 * update. Interruptions and all other phones keep the normal cleanup. */
static int updating_page;
AE3_WRAP(void, func_0053B81C, (u8 *talk)) /* Phone_deleteWindows */
{
    if (updating_page && talk == alone.talk)
        func_0038BB7C(func_0053AEDC(), *(s32 *)(talk + 0x0c), 0);
    else
        AE3_NEXT(func_0053B81C)(talk);
}

AE3_WRAP(s32, func_005EF9BC, (u8 *event)) /* PersonalPhoneEvent_isRunning */
{
    int ours = event == (u8 *)&alone;
    if (ours) {
        if (!alone.talk) return 0; /* The original event also reads the phone. */
        enum { talking = 1 };
        updating_page = *(s32 *)((u8 *)alone.talk + 0x10) == talking;
        func_0053AA40(alone.talk); /* a phone would do this */
        updating_page = 0;
    }
    s32 goes_on = AE3_NEXT(func_005EF9BC)(event);
    /* To its end, or the player has skipped it. A call that is broken off does not come here. */
    if (!goes_on && offer && (ours || (phone && event == phone + 0x400))) {
        now_heard(offer->once);
        if (offer->told)
            *offer->told = 1;
    }
    if (!goes_on && ours)
        end_alone();
    return goes_on;
}
