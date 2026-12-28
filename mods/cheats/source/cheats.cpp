#include "ae3_mod.h"
#include "mc_access.h"

// Read the choices at startup so a guard checking its surroundings never has to look up a setting by name.
static bool noDamage, keepLives, keepEnergy, keepAmmo, protectVehicles, shortCostumes;
static bool allGadgets, allCostumes, coins, games, films;
static bool ignoreHits, hideFromGuards, fullWeapons;
static f32 monkeySize, enemySize;

AE3_ON(start, (void))
{
    noDamage = ae3_setting("no_damage");
    keepLives = ae3_setting("lives");
    keepEnergy = ae3_setting("costume_energy");
    keepAmmo = ae3_setting("ammo");
    protectVehicles = ae3_setting("vehicles");
    allGadgets = ae3_setting("gadgets");
    allCostumes = ae3_setting("costumes");
    coins = ae3_setting("coins");
    games = ae3_setting("games");
    films = ae3_setting("films");
    monkeySize = ae3_setting_number("monkey_size");
    enemySize = ae3_setting_number("enemy_size");
    shortCostumes = ae3_setting("four_seconds");
    ignoreHits = ae3_setting("mesal_hits");
    hideFromGuards = ae3_setting("mesal_guards");
    fullWeapons = ae3_setting("mesal_weapons");
}

// Only the shared part of PlayerStatus that we need. The bytes between coins and purchases include the entire catch list.
struct Buttons { s32 keys[4], selected; };
struct Status {
    s32 hero, lives;
    f32 energy;
    s32 costume;
    f32 time, charge, capacity;
    s32 costumes[8], gadgets[12];
    Buttons buttons;
    u8 equipment[0xC4 - 0x80];
    s32 coins;
    u8 progress[0x306 - 0xC8];
    u8 purchases[259];
};
static_assert(__builtin_offsetof(Status, gadgets) == 0x3C && __builtin_offsetof(Status, purchases) == 0x306);
AE3_C Status D_00649910; // playerStatus
AE3_C u8 func_00207F84(void); // stage_isSnakeGame

// Both the hit reaction and the fall sequence pay here. They keep their motion, flashing, sounds and choice of a new spawn point.
AE3_WRAP(f32, func_0026FA78, (Status *player, f32 change)) // PlayerStatus_addEnergy
{
    if (noDamage && change < 0 && player == &D_00649910)
        return player->energy;
    return AE3_NEXT(func_0026FA78)(player, change);
}

// StageDeath charges a life only after the fade. Pickups still add lives.
AE3_WRAP(s32, func_0026FA1C, (Status *player, s32 change)) // PlayerStatus_addLives
{
    if (keepLives && change < 0 && player == &D_00649910)
        return player->lives;
    return AE3_NEXT(func_0026FA1C)(player, change);
}

// The energy that buys a change and the time left in a costume are separate.
AE3_WRAP(f32, func_0026FAA0, (Status *player, f32 change)) // PlayerStatus_addCostumeEnergy
{
    if (keepEnergy && change < 0 && player == &D_00649910)
        return player->charge;
    return AE3_NEXT(func_0026FAA0)(player, change);
}

// These are the game's own timer switches. Leaving by hand and changes required by the story still work.
AE3_WRAP(u8, func_00346D68, (void)) // playerDebug_isCostumeEndless
{
    if (keepEnergy && !shortCostumes)
        return 1;
    return AE3_NEXT(func_00346D68)();
}

AE3_WRAP(u8, func_00346D80, (void)) // playerDebug_isCostumeShort
{
    if (shortCostumes)
        return 1;
    return AE3_NEXT(func_00346D80)();
}

// Only shooting spends pellets here. The shop, lessons and the restoration of a loadout use a different setter.
AE3_WRAP(void, func_003509AC, (s32 kind, s32 change)) // player_addPellets
{
    if (!keepAmmo || change >= 0)
        AE3_NEXT(func_003509AC)(kind, change);
}

// Both driven combat vehicles multiply incoming damage by this factor. An empty vehicle that falls out of the world can still disappear.
AE3_WRAP(f32, func_003A5D04, (void *vehicle)) // VehicleEntity_getHpFactor
{
    if (protectVehicles)
        return 0.0f;
    return AE3_NEXT(func_003A5D04)(vehicle);
}

AE3_C u8 D_0073F810[]; // getGameValues
AE3_C s32 func_003713F8(void *, const char *); // Variables_getNumber
AE3_C void func_00371424(void *, const char *, s32); // Variables_setNumber
AE3_C s32 func_00236928(void); // gameProgress_isSurvival
AE3_C s32 D_006925C0; // pauseMenu_request
AE3_C u8 D_0069201C; // costumeMenu_isShown

enum { owned = 2, club = 1, net = 2, triangle = 3 };
alignas(16) static const char quickKey[32] = "quick_costume_type";
alignas(16) static const char quickFlag[32] = "quick_costume_flag";

// Only the choosing screens see borrowed items. In particular neither a lesson nor a title or card menu sees a false ownership bit.
template <typename T, int Count> struct Offer {
    T *items;
    T before[Count];

    Offer(T *list, T state) : items(list)
    {
        if (items)
            for (int i = 0; i < Count; ++i) {
                before[i] = items[i];
                items[i] = state;
            }
    }
    ~Offer()
    {
        if (items)
            for (int i = 0; i < Count; ++i)
                items[i] = before[i];
    }
};

static Buttons originalButtons;
static s32 originalQuick, originalFlag;

static bool borrowed(s32 item, const s32 *items)
{
    return item >= 1 && item <= 7 && items[item] != owned;
}

// Keep the last real choices, including changes made after a load.
static void rememberButtons()
{
    const Status &p = D_00649910;
    for (s32 item : p.buttons.keys)
        if (borrowed(item, p.gadgets))
            return;
    originalButtons = p.buttons;
}

static void rememberQuick()
{
    const s32 choice = func_003713F8(D_0073F810, quickKey);
    if (choice >= 1 && choice <= 7 && !borrowed(choice, D_00649910.costumes)) {
        originalQuick = choice;
        originalFlag = func_003713F8(D_0073F810, quickFlag);
    }
}

// The pause menu copies ownership into its rings, but a button change must survive the end of the menu.
AE3_WRAP(void, func_0053A728, (void *menu)) // PauseMenuTask_run
{
    if ((allGadgets || allCostumes) && D_006925C0 && !func_00207F84()) {
        if (allGadgets)
            rememberButtons();
        if (allCostumes)
            rememberQuick();
        Offer<s32, 7> tools(allGadgets ? D_00649910.gadgets + 1 : nullptr, owned);
        Offer<s32, 7> morphs(allCostumes ? D_00649910.costumes + 1 : nullptr, owned);
        AE3_NEXT(func_0053A728)(menu);
        return;
    }
    AE3_NEXT(func_0053A728)(menu);
}

// The quick gadget picker has its own copy of the available gadgets.
AE3_WRAP(void, func_002B8044, (void *buttons)) // GadgetButtons_openReel
{
    if (allGadgets)
        rememberButtons();
    Offer<s32, 7> tools(allGadgets ? D_00649910.gadgets + 1 : nullptr, owned);
    AE3_NEXT(func_002B8044)(buttons);
}

// The player and energy gauge use this test before the first morph lesson.
AE3_WRAP(s32, func_002369B4, (void)) // player_hasAnyCostume
{
    return allCostumes && !func_00207F84() ? 1 : AE3_NEXT(func_002369B4)();
}

// The morph wheel checks ownership both while drawing and while accepting a direction.
AE3_WRAP(void, func_00529FC4, (void)) // CostumeMenuTask_run
{
    Offer<s32, 7> morphs(allCostumes && D_0069201C ? D_00649910.costumes + 1 : nullptr, owned);
    AE3_NEXT(func_00529FC4)();
}

// The two stage script questions gate the doors and hints for Super Monkey and the ninja.
AE3_WRAP(s32, script_get_costume_possess, (s32 self, s32 state))
{
    Offer<s32, 1> monkey(allCostumes ? D_00649910.costumes + 7 : nullptr, owned);
    return AE3_NEXT(script_get_costume_possess)(self, state);
}

AE3_WRAP(s32, script_get_costume_possess_ninja, (s32 self, s32 state))
{
    Offer<s32, 1> ninja(allCostumes ? D_00649910.costumes + 3 : nullptr, owned);
    return AE3_NEXT(script_get_costume_possess_ninja)(self, state);
}

// The mini game and Home Theater menus copy the choice list from the collection. The shop still offers every real purchase.
AE3_WRAP(void, func_0052A780, (void *room)) // GalleryLauncher_update
{
    Offer<u8, 3> mini(games ? D_00649910.purchases + 133 : nullptr, 1);
    Offer<u8, 30> movies(films ? D_00649910.purchases + 229 : nullptr, 1);
    AE3_NEXT(func_0052A780)(room);
}

// The DVD panel asks again, including when a film returns to the list.
AE3_WRAP(void *, func_0052AB68, (void *scene)) // EntryScene_update
{
    Offer<u8, 30> movies(films ? D_00649910.purchases + 229 : nullptr, 1);
    return AE3_NEXT(func_0052AB68)(scene);
}

static bool continuing, resumeChoices;
static s32 credit;

// Continue can mean returning to the running story. Only an actual load or new game starts a new allowance.
AE3_WRAP(void *, func_00237FC0, (void)) // savedGame_continue
{
    const bool outer = continuing;
    continuing = true;
    void *scene = AE3_NEXT(func_00237FC0)();
    continuing = outer;
    return scene;
}

AE3_ON(loaded, (s32))
{
    continuing = false;
    resumeChoices = false;
}

AE3_WRAP(void, func_00236B78, (void)) // passwords_applyToGame
{
    AE3_NEXT(func_00236B78)();
    if (continuing)
        return;
    resumeChoices = false;
    if (allGadgets)
        originalButtons = D_00649910.buttons;
    if (allCostumes) {
        originalQuick = func_003713F8(D_0073F810, quickKey);
        originalFlag = func_003713F8(D_0073F810, quickFlag);
        // An older slot can itself name a borrowed quick morph. One is the game's initial choice.
        if (originalQuick != 1 && (originalQuick < 1 || originalQuick > 7 || borrowed(originalQuick, D_00649910.costumes))) {
            originalQuick = 1;
            originalFlag = 0;
        }
    }
    if (coins)
        credit = 9999 - D_00649910.coins;
}

AE3_C void *func_0029157C(void); // statusValues_get
AE3_C void func_002915EC(void *, s32); // StatusValues_setChips
struct ShopScreen {
    u8 before[5], active, padding[10];
    s32 open;
};

// Spend the extra coins only inside a shop. Pickups, high scores, Survival and the wallet stored on the card stay real.
AE3_WRAP(void, func_004EB5F4, (void *shop)) // ShopScreen_update
{
    const ShopScreen *screen = static_cast<const ShopScreen *>(shop);
    if (!coins || credit <= 0 || !screen->active || func_00236928()) {
        AE3_NEXT(func_004EB5F4)(shop);
        return;
    }
    s32 &wallet = D_00649910.coins;
    const s32 real = wallet;
    const s32 loan = credit < 9999 - real ? credit : 9999 - real;
    wallet += loan;
    if (!screen->open)
        func_002915EC(func_0029157C(), wallet);
    AE3_NEXT(func_004EB5F4)(shop);
    const s32 spent = real + loan - wallet;
    const s32 used = spent <= 0 ? 0 : spent < loan ? spent : loan;
    credit -= used;
    wallet -= loan - used;
    if (!screen->active)
        func_002915EC(func_0029157C(), wallet);
}

static bool assigned(const Buttons &buttons, s32 gadget)
{
    for (s32 key : buttons.keys)
        if (key == gadget)
            return true;
    return false;
}

// The original fallback for a busy Triangle overwrites Cross, normally the net. Keep a deliberate assignment instead.
AE3_WRAP(void, func_00237180, (void)) // player_giveClub
{
    Status &p = D_00649910;
    const bool first = allGadgets && p.gadgets[club] != owned;
    if (first && (p.buttons.keys[triangle] || assigned(p.buttons, club)))
        p.gadgets[club] = owned;
    AE3_NEXT(func_00237180)();
    if (first && !originalButtons.keys[triangle] && !assigned(originalButtons, club))
        originalButtons.keys[triangle] = club;
}

struct Choices {
    Buttons buttons;
    s32 quick, flag, costume;
    f32 time;
    bool changeButtons, changeQuick, changeCostume;
};
static Choices live;

// Keep real choices and fill gaps left by borrowed controls. Never save a borrowed morph still in use.
static void prepareChoices()
{
    Status &p = D_00649910;
    live.changeButtons = live.changeQuick = live.changeCostume = false;
    if (allGadgets) {
        live.buttons = p.buttons;
        const u32 hand = p.buttons.selected;
        const bool replaceHand = hand >= 4 || borrowed(p.buttons.keys[hand], p.gadgets);
        for (int i = 0; i < 4; ++i) {
            s32 &item = p.buttons.keys[i];
            if (borrowed(item, p.gadgets)) {
                const s32 old = originalButtons.keys[i];
                item = old >= 1 && old <= 7 && p.gadgets[old] == owned && !assigned(p.buttons, old) ? old : 0;
                live.changeButtons = true;
            }
        }
        if (live.changeButtons && p.gadgets[net] == owned && assigned(originalButtons, net) && !assigned(p.buttons, net))
            for (s32 &item : p.buttons.keys)
                if (!item) {
                    item = net;
                    break;
                }
        if (live.changeButtons && replaceHand)
            p.buttons.selected = originalButtons.selected;
        if (live.changeButtons && ((u32)p.buttons.selected >= 4 || !p.buttons.keys[p.buttons.selected]))
            for (int i = 0; i < 4; ++i)
                if (p.buttons.keys[i]) {
                    p.buttons.selected = i;
                    break;
                }
    }
    if (allCostumes) {
        if (borrowed(p.costume, p.costumes)) {
            live.costume = p.costume;
            live.time = p.time;
            live.changeCostume = true;
            p.costume = 0;
            p.time = 0;
        }
        live.quick = func_003713F8(D_0073F810, quickKey);
        if (borrowed(live.quick, p.costumes)) {
            live.flag = func_003713F8(D_0073F810, quickFlag);
            const s32 real = originalQuick >= 1 && originalQuick <= 7 ? originalQuick : 1;
            func_00371424(D_0073F810, quickKey, real);
            if (p.costumes[real] != owned && live.flag != originalFlag)
                func_00371424(D_0073F810, quickFlag, originalFlag);
            live.changeQuick = true;
        }
    }
}

static void restoreChoices()
{
    if (live.changeButtons)
        D_00649910.buttons = live.buttons;
    if (live.changeCostume) {
        D_00649910.costume = live.costume;
        D_00649910.time = live.time;
    }
    if (live.changeQuick) {
        func_00371424(D_0073F810, quickKey, live.quick);
        func_00371424(D_0073F810, quickFlag, live.flag);
    }
}

// McAccess saves its snapshot before letting the player choose a slot.
AE3_WRAP(void, func_00531A54, (McAccess *card)) // McAccess_initialize
{
    if (card->files || (!allGadgets && !allCostumes)) {
        AE3_NEXT(func_00531A54)(card);
        return;
    }
    prepareChoices();
    AE3_NEXT(func_00531A54)(card);
    restoreChoices();
}

// Save and Cancel restore that snapshot. Leave it intact until every mod, including New Game Plus, has read the real controls.
AE3_WRAP(void, func_0052F9DC, (McAccess *card)) // McAccess_close
{
    if ((live.changeButtons || live.changeQuick || live.changeCostume) && card->files && card->loaded && !*card->loaded)
        resumeChoices = true;
    AE3_NEXT(func_0052F9DC)(card);
}

AE3_ON(step, (void))
{
    if (resumeChoices) {
        resumeChoices = false;
        restoreChoices();
    }
}

// The cinema asks whether its door is open. The cinema password would also mark two monkeys caught.
static bool cinemaDoor(const char *key)
{
    const char door[] = "theater_flag";
    for (u32 i = 0; i < sizeof door; ++i)
        if (key[i] != door[i])
            return false;
    return true;
}

AE3_WRAP(s32, func_003713F8, (void *table, const char *key)) // Variables_getNumber
{
    if (films && table == D_0073F810 && key && cinemaDoor(key))
        return 1;
    return AE3_NEXT(func_003713F8)(table, key);
}

// The film list asks about the sets by number. Leave the extra rows of the catalog and the studio's progress alone.
AE3_WRAP(u8, func_0012FF24, (void *list, s32 set)) // FilmList_isSetUnlocked
{
    if (films && set >= 0 && set < 22)
        return 1;
    return AE3_NEXT(func_0012FF24)(list, set);
}

// A borrowed film must not advance the twenty-film studio unlock. The record carries the same index used by the original set check.
AE3_C const u8 *func_0012FB3C(void *); // FilmList_getCurrentFilm
AE3_WRAP(void, func_00130268, (void *list, const char *title)) // FilmList_markShown
{
    if (films) {
        alignas(16) static const char door[32] = "theater_flag";
        const u8 *record = func_0012FB3C(list);
        if (!AE3_NEXT(func_003713F8)(D_0073F810, door) || !record || record[0x86] >= 22 ||
            !AE3_NEXT(func_0012FF24)(list, record[0x86]))
            return;
    }
    AE3_NEXT(func_00130268)(list, title);
}

AE3_C const void **D_00635530; // sceneSwitch.current
AE3_C const u8 D_006ADE10[]; // FieldScene_vtable

// The book also asks for monkey size. Keep the change in the field and out of the other games and menus.
static bool inStage()
{
    return D_00635530 && *D_00635530 == D_006ADE10 && !func_00207F84();
}

AE3_WRAP(f32, func_00271EAC, (void)) // getMonkeyScale
{
    if (monkeySize != 1.1f && inStage())
        return monkeySize;
    return AE3_NEXT(func_00271EAC)();
}

AE3_WRAP(f32, func_00271EB8, (void)) // getEnemyScale
{
    if (enemySize != 1.36f && inStage())
        return enemySize;
    return AE3_NEXT(func_00271EB8)();
}

// Mesal Gear Solid has its own player. Return the same answer as the debug check for mask 4.
AE3_WRAP(s32, func_00550CB8, (void *player, void *source, s32 shape, const void *hit)) // MGSPlayerEntity_onHit
{
    if (ignoreHits)
        return 0;
    return AE3_NEXT(func_00550CB8)(player, source, shape, hit);
}

// Patrol, suspicion and pursuit ask these three questions. Cameras and scripted alarms do not.
AE3_WRAP(s32, func_003167B0, (void *senses)) // senses_getAlarm
{
    if (hideFromGuards && func_00207F84())
        return 0;
    return AE3_NEXT(func_003167B0)(senses);
}

AE3_WRAP(u8, func_00316814, (void *senses)) // senses_isSuspicious
{
    if (hideFromGuards && func_00207F84())
        return 0;
    return AE3_NEXT(func_00316814)(senses);
}

AE3_WRAP(u8, func_003167BC, (void *senses)) // senses_seesEnemy
{
    if (hideFromGuards && func_00207F84())
        return 0;
    return AE3_NEXT(func_003167BC)(senses);
}

struct Slot { s16 count, maximum; u8 disabled, padding; };
struct MesalPlayer { u8 beforeSlots[0x70 + 0x1D0]; Slot slots[4]; };
static_assert(sizeof(Slot) == 6);

// Restore finite ammunition before the game decides whether to put an empty weapon away. Keep unused and unlimited slots as they are.
AE3_WRAP(void, func_00551830, (MesalPlayer *player)) // MGSPlayerEntity_beginUpdate
{
    if (fullWeapons)
        for (s32 i = 1; i <= 3; ++i) {
            Slot &slot = player->slots[i];
            if (slot.count >= 0 && slot.maximum > 0 && slot.count < slot.maximum)
                slot.count = slot.maximum;
        }
    AE3_NEXT(func_00551830)(player);
}
