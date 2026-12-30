#include "ground.h"

struct AreaMusic {
    s32 mode, state;
    u8 pad[40];
    s32 handle;
    u8 playing;
    u8 rest[23];
    f32 volume, target, speed;
};

extern struct AreaMusic *D_006477E8;
extern u32 func_00101460(const void *, s32);           /* crc32 */
extern u8 func_0024F7E4(void *, const char *, s32 *);   /* FileReaderImpl_getFileSize */
extern u8 func_0024F8B8(void *, const char *, void *, s32); /* FileReaderImpl_readNow */
extern void func_00202DE8(f32, f32);                   /* music_fadeTo */
extern u8 *func_003704E8(s32);                         /* SHandle_h2p */
extern s32 func_0036BBE0(void *);                      /* CVabdescTask_getVabId */
extern s32 func_00400E80(s32, const void *, s32);      /* Sg2Sequence_open */
extern s32 func_00401348(s32);                         /* Sg2Sequence_stopAtOnce */
extern s32 func_00401120(s32);                         /* Sg2Sequence_play */
extern void func_0035CCF0(void *);                      /* BgmTask_applyVolume */

struct Song {
    s32 bank;
    u8 pad[8];
    s32 sequence;
    u8 rest[24];
    f32 gain;
};

/* The two pieces share their instruments. The game's area loader would
 * replace the whole bank before it knew whether the new piece could play.
 * Open only the notes. The bank closes both sequences when the fight ends. */
static _Alignas(16) u8 notes[11542];
static int open_second(s32 bank)
{
    /* readNow reports a failed read. The queued loader can keep waiting
     * for a failed request. Both direct functions take the full path. */
    const char *path = ae3_disc() == AE3_US ? "debug/us/sound/bgm/b_3_stage_b.mid" :
                       ae3_disc() == AE3_EU ? "debug/uk/sound/bgm/b_3_stage_b.mid" :
                                              "debug/jp/sound/bgm/b_3_stage_b.mid";
    u8 *instruments = bank ? func_003704E8(bank) : NULL;
    s32 size = 0;
    if (!instruments || !func_0024F7E4(NULL, path, &size) || size != (s32)sizeof notes ||
        !func_0024F8B8(NULL, path, notes, size) || func_00101460(notes, size) != 0x408de79fu)
        return -1;
    return func_00400E80(func_0036BBE0(instruments), notes, 2);
}

static struct {
    s32 owner, first, second, wanted;
    int on_foot;
    f32 gain, fade_step;
} fight;

static void prepare_song(void)
{
    struct AreaMusic *music = D_006477E8;
    if (!music || !music->playing || !music->handle) return;
    if (music->handle == fight.owner) return;
    if (!ae3_setting("world") || !(story_mode() || guest_run())) return;
    u8 *task = func_003704E8(music->handle);
    struct Song *track = task ? *(struct Song **)(task + 0x14) : NULL;
    if (!track || track->sequence < 0) return;
    fight.owner = music->handle;
    fight.first = track->sequence;
    fight.gain = track->gain;
    fight.second = open_second(track->bank);
    fight.fade_step = 0;
    fight.on_foot = 0;
    fight.wanted = -1;
}

static void request_song(int second)
{
    if (!fight.owner || fight.second < 0 || fight.on_foot == second) return;
    fight.on_foot = second;
    fight.wanted = second ? fight.second : fight.first;
}

/* The boss stops updating during pause, but the music keeps playing.
 * Let native fades for morphs, defeat and leaving the stage take priority. */
static void change_song(void)
{
    const f32 fade = 0.12f;
    struct AreaMusic *music = D_006477E8;
    if (!music || music->handle != fight.owner || !music->playing) return;
    /* In boss mode the area song keeps playing under costumes and dances. */
    if (music->state != 1 && !(music->mode == 1 && music->state >= 4 && music->state <= 7)) return;
    u8 *task = func_003704E8(fight.owner);
    struct Song *track = task ? *(struct Song **)(task + 0x14) : NULL;
    if (!track || (track->sequence != fight.first && track->sequence != fight.second)) return;
    if (music->target != 0 || music->speed != fight.fade_step) fight.fade_step = 0;
    if (track->sequence == fight.wanted) {
        if (fight.fade_step) func_00202DE8(1, fade);
    } else if (!fight.fade_step) {
        if (music->target != 1 || music->volume != 1) return;
        func_00202DE8(0, fade);
        fight.fade_step = music->speed;
        return;
    } else {
        if (music->volume > 0) return;
        /* Keep pause, the loop markers and the player's volume on the
         * same task. Only the second piece needs the roughly 2 dB trim. */
        func_00401348(track->sequence);
        track->sequence = fight.wanted;
        track->gain = fight.wanted == fight.second ? fight.gain * 0.8f : fight.gain;
        func_00401120(fight.wanted);
        func_0035CCF0(task);
        func_00202DE8(1, fade);
    }
    fight.fade_step = 0;
    fight.wanted = -1;
}

AE3_WRAP(void, func_00202CD4, (void)) /* music_update */
{
    AE3_NEXT(func_00202CD4)();
    if (fight.owner && fight.second >= 0 && fight.wanted >= 0) change_song();
}

AE3_WRAP(void, func_0044B4C8, (void *blue)) /* boss_Blue2_stateShoot */
{
    /* Skipping either half goes straight to this state, which includes
     * the three-second wait. Leave a song already playing alone. */
    request_song(1);
    AE3_NEXT(func_0044B4C8)(blue);
}

AE3_WRAP(void, func_00444B3C, (void *blue)) /* boss_Blue_doUpdate */
{
    const u8 *boss = (const u8 *)blue + (ae3_disc() == AE3_JP ? 0 : 0x10);
    if (*(const s32 *)(boss + 0x58) == 1) { /* BLUE_DEMO */
        const s32 step = *(const s32 *)(boss + 0x60);
        const f32 left = *(const f32 *)(boss + 0x6c);
        if (step == 1 && !boss[0x78] && left <= 0) {
            /* Black screen, just before the game opens D_S004. */
            prepare_song();
        } else if (step == 4 && !fight.on_foot) {
            /* The first camera counts down five seconds from the start
             * of the recording. Allow for the fade before Blue speaks. */
            const f32 cue = ae3_disc() == AE3_EU ? 1.65f : ae3_disc() == AE3_JP ? 2.08f : 1.90f;
            if (left <= 5 - cue) request_song(1);
        }
    } else if (fight.on_foot) {
        /* A retry can put Blue back on his bike in the same area. */
        request_song(0);
    }
    AE3_NEXT(func_00444B3C)(blue);
}

AE3_WRAP(void, func_00203660, (void)) /* music_endAll */
{
    fight.owner = 0;
    fight.on_foot = 0;
    AE3_NEXT(func_00203660)();
}
