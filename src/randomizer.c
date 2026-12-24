#include "randomizer.h"

#include <nitro.h>

#include "constants/heap.h"
#include "constants/items.h"
#include "constants/fieldmap.h"
#include "constants/species.h"
#include "generated/items.h"
#include "generated/move_attributes.h"
#include "generated/moves.h"
#include "generated/species.h"

#include "struct_defs/species.h"

#include "inlines.h"
#include "item.h"
#include "move_table.h"

#define RANDOM_SEED_SALT      0x5EED1234
#define LEARNSET_ENTRY_LEVEL(entry) ((entry) >> 9)
#define LEARNSET_ENTRY_MOVE(entry)  ((entry) & 0x1FF)
#define LEARNSET_END                0xFFFF
#define NUM_LEVEL_ONE_MOVES         4
#define DAMAGING_MOVE_CHANCE        80
#define DAMAGING_MOVE_MIN_POWER     60
#define MAX_REROLLS                 128

static u16 sDamagingMoves[MAX_MOVES];
static u16 sAllMoves[MAX_MOVES];
static u16 sNumDamagingMoves;
static u16 sNumAllMoves;
static BOOL sMovePoolsReady = FALSE;

static u16 sItemShuffle[MAX_ITEMS];
static u16 sHeldItemPool[MAX_ITEMS];
static u16 sNumHeldItems;
static BOOL sItemPoolsReady = FALSE;

static u32 NextRandom(u32 *state)
{
    *state = *state * 0x41C64E6D + 0x6073;
    return *state >> 16;
}

static u32 SeedFrom(u32 a, u32 b, u32 c)
{
    u32 state = (a * 0x9E3779B1) ^ (b * 0x85EBCA6B) ^ (c * 0xC2B2AE35) ^ RANDOM_SEED_SALT;

    NextRandom(&state);
    NextRandom(&state);
    NextRandom(&state);

    return state;
}

BOOL Randomizer_IsLegendary(u16 species)
{
    switch (species) {
    case SPECIES_ARTICUNO:
    case SPECIES_ZAPDOS:
    case SPECIES_MOLTRES:
    case SPECIES_MEWTWO:
    case SPECIES_MEW:
    case SPECIES_RAIKOU:
    case SPECIES_ENTEI:
    case SPECIES_SUICUNE:
    case SPECIES_LUGIA:
    case SPECIES_HO_OH:
    case SPECIES_CELEBI:
    case SPECIES_REGIROCK:
    case SPECIES_REGICE:
    case SPECIES_REGISTEEL:
    case SPECIES_LATIAS:
    case SPECIES_LATIOS:
    case SPECIES_KYOGRE:
    case SPECIES_GROUDON:
    case SPECIES_RAYQUAZA:
    case SPECIES_JIRACHI:
    case SPECIES_DEOXYS:
    case SPECIES_UXIE:
    case SPECIES_MESPRIT:
    case SPECIES_AZELF:
    case SPECIES_DIALGA:
    case SPECIES_PALKIA:
    case SPECIES_HEATRAN:
    case SPECIES_REGIGIGAS:
    case SPECIES_GIRATINA:
    case SPECIES_CRESSELIA:
    case SPECIES_PHIONE:
    case SPECIES_MANAPHY:
    case SPECIES_DARKRAI:
    case SPECIES_SHAYMIN:
    case SPECIES_ARCEUS:
        return TRUE;
    default:
        return FALSE;
    }
}

static BOOL IsRivalStarterLine(u16 species)
{
    switch (species) {
    case SPECIES_TURTWIG:
    case SPECIES_GROTLE:
    case SPECIES_TORTERRA:
    case SPECIES_CHIMCHAR:
    case SPECIES_MONFERNO:
    case SPECIES_INFERNAPE:
    case SPECIES_PIPLUP:
    case SPECIES_PRINPLUP:
    case SPECIES_EMPOLEON:
        return TRUE;
    default:
        return FALSE;
    }
}

u8 Randomizer_ExtraEncounterTimeMask(int mapID, int extraIdx)
{
    u32 state = SeedFrom(mapID, extraIdx, 0x2B7D);

    return 1 + NextRandom(&state) % 7;
}

u16 Randomizer_RandomWildSpecies(u16 species, int mapID, BOOL sinnohOnly)
{
    u16 newSpecies;
    // Route 201 uses its own salt so its replacements differ from the earlier roll
    u32 state = SeedFrom(mapID, species, mapID == MAP_HEADER_ROUTE_201 ? 0x3D91 : 0x5A17);

    do {
        if (sinnohOnly) {
            // first half of the game: Sinnoh dex only (#387-#493)
            newSpecies = SPECIES_TURTWIG + NextRandom(&state) % (SPECIES_ARCEUS - SPECIES_TURTWIG + 1);
        } else {
            newSpecies = 1 + NextRandom(&state) % NATIONAL_DEX_COUNT;
        }
    } while (Randomizer_IsLegendary(newSpecies));

    return newSpecies;
}

u16 Randomizer_TrainerSpecies(u16 species, int trainerID, BOOL isRival, int slot)
{
    if (Randomizer_IsLegendary(species)) {
        return species;
    }

    if (isRival && IsRivalStarterLine(species)) {
        return species;
    }

    u32 state = SeedFrom(trainerID, slot, species);
    u16 newSpecies;

    do {
        newSpecies = 1 + NextRandom(&state) % NATIONAL_DEX_COUNT;
    } while (Randomizer_IsLegendary(newSpecies));

    return newSpecies;
}

static void BuildItemPools(void)
{
    static u8 itemPocket[MAX_ITEMS];
    static u16 pocketItems[MAX_ITEMS];
    static u16 shuffledItems[MAX_ITEMS];
    int i, j;

    sNumHeldItems = 0;

    for (i = 0; i < MAX_ITEMS; i++) {
        sItemShuffle[i] = i;
        itemPocket[i] = POCKET_MAX;

        if (i == ITEM_NONE) {
            continue;
        }

        u32 pocket = Item_LoadParam(i, ITEM_PARAM_FIELD_POCKET, HEAP_ID_SYSTEM);
        u32 price = Item_LoadParam(i, ITEM_PARAM_PRICE, HEAP_ID_SYSTEM);

        if (price == 0 || pocket == POCKET_KEY_ITEMS || pocket == POCKET_MAIL || Item_IsMail(i)) {
            continue;
        }

        if (pocket == POCKET_TMHMS) {
            if (i >= ITEM_HM01) {
                continue;
            }
        } else {
            sHeldItemPool[sNumHeldItems++] = i;
        }

        itemPocket[i] = pocket;
    }

    for (int pocket = 0; pocket < POCKET_MAX; pocket++) {
        u16 count = 0;

        for (i = 0; i < MAX_ITEMS; i++) {
            if (itemPocket[i] == pocket) {
                pocketItems[count++] = i;
            }
        }

        if (count < 2) {
            continue;
        }

        u32 state = SeedFrom(pocket, count, 0x17E3);

        for (j = 0; j < count; j++) {
            shuffledItems[j] = pocketItems[j];
        }

        for (j = count - 1; j > 0; j--) {
            u32 k = NextRandom(&state) % (j + 1);
            u16 temp = shuffledItems[j];

            shuffledItems[j] = shuffledItems[k];
            shuffledItems[k] = temp;
        }

        for (j = 0; j < count; j++) {
            sItemShuffle[pocketItems[j]] = shuffledItems[j];
        }
    }

    sItemPoolsReady = TRUE;
}

u16 Randomizer_RandomHeldItem(void)
{
    if (!sItemPoolsReady) {
        BuildItemPools();
    }

    return sHeldItemPool[LCRNG_RandMod(sNumHeldItems)];
}

u16 Randomizer_ShuffleFoundItem(u16 item)
{
    if (!sItemPoolsReady) {
        BuildItemPools();
    }

    if (item >= MAX_ITEMS) {
        return item;
    }

    return sItemShuffle[item];
}

static void BuildMovePools(void)
{
    sNumDamagingMoves = 0;
    sNumAllMoves = 0;

    for (int move = 1; move < MAX_MOVES; move++) {
        if (move == MOVE_STRUGGLE) {
            continue;
        }

        sAllMoves[sNumAllMoves++] = move;

        if (MoveTable_LoadParam(move, MOVEATTRIBUTE_POWER) >= DAMAGING_MOVE_MIN_POWER) {
            sDamagingMoves[sNumDamagingMoves++] = move;
        }
    }

    sMovePoolsReady = TRUE;
}

static u16 PickMove(int narcIndex, int slot, const u16 *used, int numUsed)
{
    u16 move = MOVE_POUND;

    for (int attempt = 0; attempt < MAX_REROLLS; attempt++) {
        u32 state = SeedFrom(narcIndex, slot, attempt);

        if (NextRandom(&state) % 100 < DAMAGING_MOVE_CHANCE) {
            move = sDamagingMoves[NextRandom(&state) % sNumDamagingMoves];
        } else {
            move = sAllMoves[NextRandom(&state) % sNumAllMoves];
        }

        BOOL duplicate = FALSE;

        for (int i = 0; i < numUsed; i++) {
            if (LEARNSET_ENTRY_MOVE(used[i]) == move) {
                duplicate = TRUE;
                break;
            }
        }

        if (!duplicate) {
            break;
        }
    }

    return move;
}

void Randomizer_RandomizeLearnset(int narcIndex, u16 *learnset)
{
    u16 original[MAX_LEARNSET_ENTRIES + 1];
    int numOriginal = 0;
    int numOut = 0;
    int i;

    if (!sMovePoolsReady) {
        BuildMovePools();
    }

    while (numOriginal < MAX_LEARNSET_ENTRIES && learnset[numOriginal] != LEARNSET_END) {
        original[numOriginal] = learnset[numOriginal];
        numOriginal++;
    }

    for (i = 0; i < NUM_LEVEL_ONE_MOVES; i++) {
        learnset[numOut] = PickMove(narcIndex, numOut, learnset, numOut) | (1 << 9);
        numOut++;
    }

    for (i = 0; i < numOriginal && numOut < MAX_LEARNSET_ENTRIES; i++) {
        u16 level = LEARNSET_ENTRY_LEVEL(original[i]);

        if (level <= 1) {
            continue;
        }

        learnset[numOut] = PickMove(narcIndex, numOut, learnset, numOut) | (level << 9);
        numOut++;
    }

    learnset[numOut] = LEARNSET_END;
}
