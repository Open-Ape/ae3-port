#include "carry.h"
#include "title_menu.h"
#include "mc_access.h"

// What a new story brings along, and two switches: races ahead of the story, and monkeys with better eyes.
// Whatever ends up in a saved game could have been written there by the game itself. So every save goes on without this mod.

namespace {
enum { locked = 1, owned = 2 };                     // what the game keeps for something that the player does not have yet, or has
enum { club = 1, net = 2, monkey = 7 };             // two gadgets and a costume
enum Carry { nothing, gear, collection, password }; // the order in mod.json

struct Gear {
    s32 costumes[8], gadgets[12], buttons[4], current;
};
struct Status { // playerStatus
    u8 hero[0x18];
    f32 stocks; // room for costume energy, 100 for each stock
    Gear gear;
    s32 pellet, ammo[3], mostAmmo[3];
    s32 car, cars[4], dance, dances[4];
    s32 coins, mostCoins;
    u8 caught[570], goods[259];
};
static_assert(__builtin_offsetof(Status, coins) == 0xC4 && __builtin_offsetof(Status, goods) == 0x306);

Carry carry;
bool trials, sight;
}

AE3_C Status D_00649910;                   // playerStatus
AE3_C u8 D_0073F810[];                     // the named values saved in this slot
AE3_C s32 func_00236928(void);             // gameProgress_isSurvival
AE3_C s32 func_00236908(void);             // gameProgress_isSecondRound
AE3_C void func_0026FB24(Status *, s32);   // PlayerStatus_setChips
AE3_C void func_002376B0(void);            // player_giveAllGear

void carry_start(void)
{
    carry = static_cast<Carry>(ae3_setting("carry"));
    trials = ae3_setting("trials");
    sight = ae3_setting("sight");
}

AE3_C s32 func_003713F8(void *table, const char *key);

// ---- What comes along -----------------------------------------------------------------------------------------------------------------------------------

namespace {
Status source;       // the player of the story save that was used last
s32 sourceSlot = -1; // its slot. -1: there is none
u64 newestTime;
}

// A game of Survival is no source. It owns all gear from its first minute on, and nothing else.
static bool remember(s32 slot)
{
    if ((carry != gear && carry != collection) || func_00236928())
        return false;
    source = D_00649910;
    sourceSlot = slot;
    return true;
}

// At its start the game unpacks the six slots one after the other, to see what they open in the title. Until the player uses one, the newest counts. The
// game's own list of saves begins with that one too.
AE3_WRAP(bool, func_00531F18, (McAccess *card, s32 slot)) // McAccess_decodeData
{
    const bool valid = AE3_NEXT(func_00531F18)(card, slot);
    if (!valid || static_cast<u32>(slot) >= 6) return valid;
    const u64 time = card->slots[slot].modified;
    if ((sourceSlot < 0 || time > newestTime) && remember(slot))
        newestTime = time;
    return valid;
}

void carry_loaded(s32 slot) { remember(slot); }

// The slot number is valid at saved, but the real player returns only when the menu closes.
static s32 savedSlot = -1, closingSlot = -1;
void carry_saved(s32 slot) { savedSlot = slot; }

// While the card menu is open, playerStatus shows the slot under the cursor. Closing the menu brings the player back.
AE3_WRAP(void, func_0052F9DC, (McAccess *card)) // McAccess_close
{
    clear_slot_label();
    closingSlot = savedSlot;
    savedSlot = -1;
    AE3_NEXT(func_0052F9DC)(card);
    closingSlot = -1;
}

// restoreGame reads the player first and then the saved variables (including Survival).
// Both now match the card, before Cheats can put its loans back on the live player.
AE3_WRAP(s32, func_003713E0, (void *table, const u8 *data)) // Variables_read
{
    const s32 used = AE3_NEXT(func_003713E0)(table, data);
    if (closingSlot >= 0 && table == D_0073F810)
        remember(closingSlot);
    return used;
}

static void bring(s32 *to, const s32 *from)
{
    for (s32 i = 1; i <= 7; ++i) // there are seven gadgets, and seven costumes
        if (from[i] == owned)
            to[i] = owned;
}

static void bringGear()
{
    Gear &now = D_00649910.gear;
    bring(now.costumes, source.gear.costumes);
    bring(now.gadgets, source.gear.gadgets);

    // The story begins with a catch. So the old buttons come along if the net is on one of them, and with the net in the hand.
    s32 hand = 0;
    while (hand < 4 && source.gear.buttons[hand] != net)
        ++hand;
    if (hand < 4) {
        for (s32 i = 0; i < 4; ++i)
            now.buttons[i] = source.gear.buttons[i];
        now.current = hand;
    } else if (now.gadgets[club] == owned) {
        now.buttons[3] = club; // on Triangle, as for a player who gets their first club. The game does that only for them
    }
}

static void bringPurchases()
{
    Status &now = D_00649910;
    if (source.coins > now.coins)
        func_0026FB24(&now, source.coins);
    if (source.stocks > now.stocks)
        now.stocks = source.stocks;
    for (s32 i = 1; i < 3; ++i)
        now.ammo[i] = source.ammo[i];
    // The three other R.C. Cars stay in the shop. The scene that hands over the first car needs that one, and with another one in use the game stops there.
    for (s32 i = 0; i < 259; ++i)
        if (source.goods[i] && (i < 130 || i > 132))
            now.goods[i] = 1;
}

static void bringThings()
{
    if (carry == password) {
        func_002376B0();
        func_0026FB24(&D_00649910, 9999);
        // The three mini games and the three DVDs. The makers' own password for one of the DVDs would also catch two monkeys.
        for (s32 i = 0; i < 3; ++i)
            D_00649910.goods[133 + i] = D_00649910.goods[256 + i] = 1;
    } else if (sourceSlot < 0) {
        ae3_log("There is no story save to bring things from. The story starts as usual.");
    } else {
        bringGear();
        if (carry == collection)
            bringPurchases();
        ae3_log("The new story brings things from the save in slot %d.", sourceSlot + 1);
    }
}

AE3_WRAP(void, func_00236B78, (void)) // passwords_applyToGame
{
    // The things come first. The makers' passwords, and other mods that give something here, then see what the player already has.
    if (carry != nothing && naming_plus()) {
        bringThings();
        if (D_00649910.gear.costumes[monkey] == owned) brought_monkey();
    }
    AE3_NEXT(func_00236B78)();
}

// All lessons but one ask how far the story is. The one of the second round asks whether the player has the Monkey costume. Whoever brought it along gets
// this lesson too, as long as they have not been there.
AE3_WRAP(void, func_00235560, (void *gift, const void *area)) // findNewEquipment
{
    alignas(16) static const char visited[32] = "enter_tb_saru";
    s32 &costume = D_00649910.gear.costumes[monkey];
    const bool due = our_story() && (has_brought_monkey() || carry != nothing) && costume == owned && !func_003713F8(D_0073F810, visited);
    if (due)
        costume = locked;
    AE3_NEXT(func_00235560)(gift, area);
    if (due)
        costume = owned;
}

// ---- Better eyes ----------------------------------------------------------------------------------------------------------------------------------------

AE3_C u8 func_00207F84(void);  // stage_isSnakeGame
AE3_C s32 func_00236634(void); // gameMode_get

AE3_WRAP(f32, func_00575F18, (const void *memory, s32 action)) // memory_getSightDistance
{
    const f32 distance = AE3_NEXT(func_00575F18)(memory, action); // it depends on the monkey, and on what the player does
    if (sight && our_story() && func_00236634() == 0 && !func_00207F84())
        return distance * 1.25f;
    return distance;
}

// ---- Races ahead of the story ---------------------------------------------------------------------------------------------------------------------------
//
// In the second round the game offers all races itself, in the first one those of the stages that the story has left behind. This switch adds the newest stage
// and all that come after it. Such a race is practice: the game keeps a copy of the player and of the values at the beginning of each stage, and here that
// copy comes back when the race is over, however it ends.

namespace {
enum { boss6 = 24, lastStage = 26 };        // in the order of the gate. 27 is the last fight, which only the second round has
enum { accept = 5, cancel = 6, start = 9 }; // MenuKeys
enum { timeAttack = 3 };                    // the mode of a stage

struct Stage {
    char name[32], progress[32]; // the second is what "stage_progress" says while this stage is the newest one
};

s32 newest;    // the newest stage of the story, while the gate waits for a choice
bool choosing; // it waits
bool entering; // a practice race begins
bool practice; // it runs
}

AE3_C s32 D_0073FF28, D_0073FF2C;                         // warpGate_stage, warpGate_newestStage
AE3_C const Stage D_0073FF50[];                           // warpGate_stages
AE3_C u8 D_0073B66C;                                      // stageClear_isRecord
AE3_C s32 func_0025C8D0(const Stage *, s32);              // stage_countCaughtMonkeys
AE3_C s32 func_0025C9E0(const Stage *, s32);              // stage_countMonkeys
AE3_C void func_0038DAC8(void *layout, s32 part, s32 on); // Layout_clearPictureFlags
AE3_C void func_00271360(void);                           // playStatus_restoreStageStart
AE3_C void *func_0020C2F4(const char *area, s32 mode);    // createStageScene

static bool racesEarly() { return our_story() && trials && !func_00236908(); }

// The gate. D_0073FF2C stays the real limit, and only those parts see another one that would hide a stage or refuse a race.

void carry_choose(void (*next)(void)) // warpGate_choose
{
    newest = D_0073FF2C;
    choosing = racesEarly();
    next();
    choosing = false;
    D_0073FF2C = newest;
}

// The row, also while it fades out. From the newest stage on, a picture has no star or cross unless all monkeys of the stage are caught.
struct StageRow {
    void *layout;
    f32 other[3];
    s16 marks[28];
};
void carry_row(void *raw, f32 opacity, void (*next)(void *, f32))
{
    StageRow *row = static_cast<StageRow *>(raw);
    const bool early = racesEarly();
    const s32 limit = D_0073FF2C;
    if (early)
        D_0073FF2C = lastStage;
    next(row, opacity);
    if (!early)
        return;
    D_0073FF2C = limit;
    for (s32 i = limit; i <= lastStage; ++i)
        if (i == boss6 || func_0025C8D0(&D_0073FF50[i], 0) != func_0025C9E0(&D_0073FF50[i], 0))
            func_0038DAC8(row->layout, row->marks[i], 12);
}

void carry_clear_mark(void *mark, void (*next)(void *)) // StageClearMark_draw
{
    if (!racesEarly() || D_0073FF28 <= D_0073FF2C) // it would call boss6 done, which has no monkeys at all
        next(mark);
}

AE3_WRAP(void, func_0053E978, (void *help)) // StageModeHelp_draw
{
    const s32 stage = D_0073FF28;
    if (choosing) { // the help of a stage that the story has left behind: Start works
        D_0073FF28 = 0;
        D_0073FF2C = 1;
    }
    AE3_NEXT(func_0053E978)(help);
    if (choosing) {
        D_0073FF28 = stage;
        D_0073FF2C = newest;
    }
}

AE3_WRAP(void, func_0053EC64, (void *arrows)) // StageArrows_draw
{
    if (choosing)
        D_0073FF2C = lastStage;
    AE3_NEXT(func_0053EC64)(arrows);
}

// The gate asks for one button after the other, and compares with the limit after that. Right goes on to the last stage, and Start works everywhere. A stage
// ahead of the story can only be raced, and whoever leaves the gate there leaves it at the newest one.
AE3_WRAP(s32, func_0038AA78, (void *keys, s32 repeat)) // MenuKeys_get
{
    const s32 key = AE3_NEXT(func_0038AA78)(keys, repeat);
    if (!choosing)
        return key;
    D_0073FF2C = key == start ? lastStage + 1 : lastStage;
    if (D_0073FF28 > newest) {
        if (key == accept)
            return 0;
        if (key == cancel)
            D_0073FF28 = newest;
    }
    return key;
}

// The race. The gate leaves its choice in D_0073FF28, also for a race that begins again after a death or from the pause menu.

static bool isAhead(s32 mode) { return mode == timeAttack && D_0073FF28 >= D_0073FF2C && racesEarly(); }

// What the game notes on the way in lies before its copy and would stay: this stage is the last one entered, its lesson has been given, its area visited.
AE3_WRAP(void, func_003714F4, (void *table, const char *key, const void *text)) // Variables_setText
{
    if (!carry_skip_write(table))
        AE3_NEXT(func_003714F4)(table, key, text);
}

int carry_skip_write(const void *table)
{
    return entering && table == D_0073F810;
}

struct StageStart {
    u8 other[0x30];
    s32 mode;
};
AE3_WRAP(void, func_004E5E54, (StageStart *scene)) // StageStartScene_begin
{
    alignas(16) static const char chosen[32] = "stage_last_chosen"; // the gate writes this one in every picture
    if (isAhead(scene->mode)) {
        func_003714F4(D_0073F810, chosen, D_0073FF50[D_0073FF2C].name);
        entering = true;
    }
    AE3_NEXT(func_004E5E54)(scene);
    entering = false;
}

// All gear for one race. The player's own buttons stay, and the free ones get what the game would put there.
static void lendGear()
{
    Gear &now = D_00649910.gear;
    const Gear own = now;
    func_002376B0();
    for (s32 i = 0; i < 4; ++i) {
        bool keep = own.buttons[i];
        for (s32 gadget : own.buttons)
            keep = keep || gadget == now.buttons[i];
        if (keep)
            now.buttons[i] = own.buttons[i];
    }
}

void carry_before_stage(s32 mode)
{
    practice = entering = isAhead(mode);
}

void carry_after_stage(void)
{
    alignas(16) static const char progress[32] = "stage_progress";
    entering = false;
    if (!practice)
        return;
    lendGear();
    // During the race the story is one stage further, as when the game itself first offers this race. In the newest stage it would wait for Specter instead.
    func_003714F4(D_0073F810, progress, D_0073FF50[D_0073FF28 + 1].progress);
}

AE3_C void func_00270DA8(void); // playStatus_endStage
void carry_end_stage(void)
{
    if (practice)
        func_00271360();
    practice = false;
}

AE3_WRAP(void, func_004EE0A0, (void *scene)) // StageClearScene_begin
{
    AE3_NEXT(func_004EE0A0)(scene);
    if (practice)
        D_0073B66C = 0; // the time is not kept, so it is no record
}

AE3_WRAP(void *, func_004EE6B8, (void *scene)) // StageClearScene_createNext
{
    if (!practice)
        return AE3_NEXT(func_004EE6B8)(scene);
    // After the end of a race that is not kept, the newest stage would count as done in the story.
    alignas(16) static const char station[32] = "travel_a";
    func_00270DA8();
    return func_0020C2F4(station, 0);
}
