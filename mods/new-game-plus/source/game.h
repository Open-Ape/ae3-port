#ifndef NGP_GAME_H
#define NGP_GAME_H
#include "ae3_mod.h"

struct Sprite {
    void *vtable;
    u32 flags;
    f32 x, y, left, top, corners[6], anchor[2], scale[3], grow[2], turn[5];
    u16 width, height;
    f32 u, v, endU, endV;
    u32 color[4], blend, tile;
    struct { void *prev, *next; s32 layer; struct Sprite *self; } link;
    s32 texture;
    u16 texWidth, texHeight;
};
_Static_assert(sizeof(struct Sprite) == 0xa4, "sprite size");

struct Action {
    char name[32];
    f32 from[4], to[4];
    u32 flags;
    u16 args, arg, verbs, verb, links, link;
};
struct Placement {
    char name[32], label[32];
    f32 pos[4], rot[4], scale[4];
    u32 shape, count, link, reserved; /* link: 0, or 1 + the number of the line behind the others, with the next place */
    char lines[][32];
};
_Static_assert(sizeof(struct Placement) == 128, "placement layout");

extern const f32 D_00635488; /* game_pictureTime */
extern u8 **D_0064943C; /* scene camera, then the prepared camera */
extern const struct { u32 held, pressed; f32 x, y; } D_006496F8;
extern u8 D_00649730[]; /* stickInputs */
extern u8 D_00649910[]; /* playerStatus */
extern void *D_00649D60; /* stagePlaceholders */
extern char D_0073F810[]; /* saved game values */
extern _Bool func_00108AB8(void); /* boss_isPlayerAlive */
extern const char *func_00159C20(void); /* language_getCode */
extern void func_001E825C(const u8 *, s32, const char *, s32); /* text_addFile */
extern void func_001E8380(const char *); /* text_removeFile */
extern s32 func_001E85CC(const char *, const char *); /* text_exists */
extern const char *func_00207F78(void); /* stage_getAreaName */
extern void func_002082CC(const char *,const char *); /* stageCommand_changeArea */
extern void *func_0020B130(const void *); /* entities_find */
extern u8 *func_0020B150(const char *); /* entities_findByName */
extern u8 *func_0020B288(void); /* entities_getProcess */
extern void *func_00221644(void); /* getPlayer */
extern s32 func_00236634(void); /* gameMode_get */
extern s32 func_00236908(void); /* gameProgress_isSecondRound */
extern s32 func_00236928(void); /* gameProgress_isSurvival */
extern s32 func_002374E8(const char *); /* gameProgress_isAt */
extern void *func_00252B3C(void *, const char *, void *, s32); /* FileReader_load */
extern s32 func_00252B54(void *, const char *); /* FileReader_exists */
extern s32 func_00252B8C(void *, const char *); /* FileReader_free */
extern void *func_00252C18(void *); /* FileReader_getDefaultAllocator */
extern void *func_00252E1C(void); /* fileReader */
extern void *func_00253074(void); /* i3rTable */
extern s32 func_00253260(void *, const char *); /* I3rTable_find */
extern s32 func_0025B1E0(void *); /* Task_getStep */
extern void *func_0025F0CC(void); /* getMotionTable */
extern s32 func_0025F14C(void *, const char *); /* MotionTable_find */
extern s32 func_0026CC60(void); /* screenFade_isBusy */
extern s32 func_0026FAC0(void *, s32); /* PlayerStatus_addChips */
extern void *func_00271710(void); /* getStageValues */
extern void *func_00271764(void); /* getAreaValues */
extern void *func_0027240C(void *, const char *); /* PlaceholderTable_find */
extern void func_00276598(void *, f32); /* Puppet_setAngle */
extern s32 func_00284178(void); /* screen_isPictureDropped */
extern void func_00288BD4(struct Sprite *, s32, u8); /* Sprite_setPriority */
extern void *func_00290F68(const char *); /* findArea */
extern u8 *func_0029157C(void); /* statusValues_get */
extern void *func_0030C15C(void *, const char *, f32, f32); /* monkeyProcess_createMotion */
extern void *func_0030FFD0(void *, void *); /* findTriangle */
extern void func_003103A8(void *, s32); /* monkeyBody_setMood */
extern void *func_00310F34(void *, void *); /* createStun */
extern s32 func_003161B8(void **, s32, s32, s32); /* monkeyTask_update */
extern u8 func_00317714(void *); /* monkeyBody_seesDance */
extern void func_00317DFC(void *, void *); /* noticeHit */
extern s32 func_0031B7BC(const char *); /* motion_findByName */
extern u8 *func_00352868(void *); /* AimTarget_getEntity */
extern s32 func_0035E55C(u8 strict); /* SoundStream_isAnyPlaying */
extern s32 func_00362178(const void *); /* sound_play */
extern void *func_0036ED64(u32); /* heap_initAndAllocate */
extern void func_0036EDE8(void *); /* MemoryManager_free */
extern s32 func_0036EED0(void); /* MemoryManager_getLargestFree */
extern void func_00371424(void *, const char *, s32); /* Variables_setNumber */
extern void func_003714A0(char *, void *, const char *); /* Variables_getText */
extern void func_003714F4(void *, const char *, const void *); /* Variables_setText */
extern void func_0037AC30(const char *, const char *, const char *); /* messagePipe_sendNameToEntity */
extern s32 func_0037D360(void); /* trapSingle_isInDemo */
extern struct Sprite *func_0038EBA0(void *, s32); /* Layout_getSprite */
extern f32 func_0041D640(f32,f32); /* atan2f */
extern const char *func_004D60D0(void); /* StageCommand_current. It begins with the name of the command */
extern s32 func_004D6EEC(void); /* StageDeath_isLastDeath: no life and no energy is left */
extern s32 func_005DF9C8(u8 *, u8 *); /* HeroSwitchEntity_onHit */

static inline const u8 *hero_body(const u8 *player)
{
    const u8 *control = player ? *(const u8 *const *)(player + 0x58) : NULL;
    return control ? *(const u8 *const *)(control + 0x40) : NULL;
}

static inline int hero_free(const u8 *body) { return body && !body[0x47d]; }
static inline int hero_action(const u8 *body) { return *(const s32 *)(body + 0x840); }
static inline int hero_walks(const u8 *player)
{
    const u8 *body = hero_body(player);
    if (!hero_free(body)) return 0;
    int action = hero_action(body);
    return action == 14 || action == 17 || action == 21 || action == 22; /* stand, sneak, start run, run */
}

static inline int all_running(const u8 *objects)
{
    return objects && *(const u32 *)(objects + 0x408) == 0xffffffffu;
}
#endif
