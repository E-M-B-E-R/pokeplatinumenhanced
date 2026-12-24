#include "trainer_data.h"

#include "constants/battle.h"
#include "constants/pokemon.h"
#include "constants/species.h"
#include "generated/items.h"
#include "generated/trainer_message_types.h"
#include "generated/trainers.h"

#include "struct_defs/trainer.h"

#include "data/trainer_class_genders.h"

#include "charcode_util.h"
#include "field_battle_data_transfer.h"
#include "heap.h"
#include "inlines.h"
#include "math_util.h"
#include "message.h"
#include "narc.h"
#include "party.h"
#include "pokemon.h"
#include "randomizer.h"
#include "savedata.h"
#include "savedata_misc.h"
#include "string_gf.h"

static void TrainerData_BuildParty(FieldBattleDTO *dto, int battler, enum HeapID heapID, u8 partyReferenceLevel);
static u8 CalcPartyReferenceLevel(Party *party);
static int CalcTrainerLevelDelta(const FieldBattleDTO *dto, int battler, const void *trparty, u8 partyReferenceLevel);
static int GetTrainerClassLevelBonus(int trainerClass);
static void FillGymLeaderParty(Party *party, Pokemon *mon);
static void GiveEmptyHeldItemsBerries(Party *party);

void Trainer_Encounter(FieldBattleDTO *dto, const SaveData *saveData, enum HeapID heapID)
{
    Trainer trdata;
    Party *playerParty = SaveData_GetParty((SaveData *)saveData);
    u8 partyReferenceLevel = CalcPartyReferenceLevel(playerParty);
    MessageLoader *msgLoader = MessageLoader_Init(MSG_LOADER_LOAD_ON_DEMAND, NARC_INDEX_MSGDATA__PL_MSG, TEXT_BANK_NPC_TRAINER_NAMES, heapID);
    const charcode_t *rivalName = MiscSaveBlock_RivalName(SaveData_MiscSaveBlockConst(saveData));

    for (int i = 0; i < MAX_BATTLERS; i++) {
        if (!dto->trainerIDs[i]) {
            continue;
        }

        Trainer_Load(dto->trainerIDs[i], &trdata);
        dto->trainer[i] = trdata;

        if (trdata.header.trainerType == TRAINER_CLASS_RIVAL) {
            CharCode_Copy(dto->trainer[i].name, rivalName);
        } else {
            String *trainerName = MessageLoader_GetNewString(msgLoader, dto->trainerIDs[i]);
            String_ToChars(trainerName, dto->trainer[i].name, TRAINER_NAME_LEN + 1);
            String_Free(trainerName);
        }

        TrainerData_BuildParty(dto, i, heapID, partyReferenceLevel);
    }

    dto->battleType |= trdata.header.battleType;
    MessageLoader_Free(msgLoader);
}

u32 Trainer_LoadParam(int trainerID, enum TrainerDataParam paramID)
{
    // TODO: can this be trainerheader?
    u32 result;
    Trainer trdata;

    Trainer_Load(trainerID, &trdata);

    switch (paramID) {
    case TRDATA_TYPE:
        result = trdata.header.monDataType;
        break;

    case TRDATA_CLASS:
        result = trdata.header.trainerType;
        break;

    case TRDATA_SPRITE:
        result = trdata.header.sprite;
        break;

    case TRDATA_PARTY_SIZE:
        result = trdata.header.partySize;
        break;

    case TRDATA_ITEM_1:
    case TRDATA_ITEM_2:
    case TRDATA_ITEM_3:
    case TRDATA_ITEM_4:
        result = trdata.header.items[paramID - TRDATA_ITEM_1];
        break;

    case TRDATA_AI_MASK:
        result = trdata.header.aiMask;
        break;

    case TRDATA_BATTLE_TYPE:
        result = trdata.header.battleType;
        break;
    }

    return result;
}

BOOL Trainer_HasMessageType(int trainerID, enum TrainerMessageType msgType, enum HeapID heapID)
{
    NARC *narc; // must declare up here to match
    u16 offset, data[2];

    BOOL result = FALSE;
    int size = NARC_GetMemberSizeByIndexPair(NARC_INDEX_POKETOOL__TRMSG__TRTBL, 0);
    NARC_ReadFromMemberByIndexPair(&offset, NARC_INDEX_POKETOOL__TRMSG__TRTBLOFS, 0, trainerID * 2, 2);
    narc = NARC_ctor(NARC_INDEX_POKETOOL__TRMSG__TRTBL, heapID);

    while (offset != size) {
        NARC_ReadFromMember(narc, 0, offset, 4, data);

        if (data[0] == trainerID && data[1] == msgType) {
            result = TRUE;
            break;
        }

        if (data[0] != trainerID) {
            break;
        }

        offset += 4;
    }

    NARC_dtor(narc);
    return result;
}

void Trainer_LoadMessage(int trainerID, enum TrainerMessageType msgType, String *string, enum HeapID heapID)
{
    NARC *narc; // must declare up here to match
    u16 offset, data[2];

    int size = NARC_GetMemberSizeByIndexPair(NARC_INDEX_POKETOOL__TRMSG__TRTBL, 0);
    NARC_ReadFromMemberByIndexPair(&offset, NARC_INDEX_POKETOOL__TRMSG__TRTBLOFS, 0, trainerID * 2, 2);
    narc = NARC_ctor(NARC_INDEX_POKETOOL__TRMSG__TRTBL, heapID);

    while (offset != size) {
        NARC_ReadFromMember(narc, 0, offset, 4, data);

        if (data[0] == trainerID && data[1] == msgType) {
            MessageBank_GetStringFromNARC(NARC_INDEX_MSGDATA__PL_MSG, TEXT_BANK_NPC_TRAINER_MESSAGES, offset / 4, heapID, string);
            break;
        }

        offset += 4;
    }

    NARC_dtor(narc);

    if (offset == size) {
        String_Clear(string);
    }
}

void Trainer_Load(int trainerID, Trainer *trdata)
{
    NARC_ReadWholeMemberByIndexPair(trdata, NARC_INDEX_POKETOOL__TRAINER__TRDATA, trainerID);
}

void Trainer_LoadParty(int trainerID, void *trparty)
{
    NARC_ReadWholeMemberByIndexPair(trparty, NARC_INDEX_POKETOOL__TRAINER__TRPOKE, trainerID);
}

u8 TrainerClass_Gender(int trclass)
{
    return sTrainerClassGender[trclass];
}

/**
 * @brief Build the party for a trainer as loaded in the FieldBattleDTO struct.
 *
 * @param dto  The parent FieldBattleDTO struct containing trainer data.
 * @param battler       Which battler's party is to be loaded.
 * @param heapID        Heap on which to perform any allocations.
 */
static void TrainerData_BuildParty(FieldBattleDTO *dto, int battler, enum HeapID heapID, u8 partyReferenceLevel)
{
    // must make declarations C89-style to match
    void *buf;
    int i, j;
    u32 genderMod, rnd, oldSeed;
    u8 ivs;
    int levelDelta;
    Pokemon *mon;

    oldSeed = LCRNG_GetSeed();

    // alloc enough space to support the maximum possible data size
    Party_InitWithCapacity(dto->parties[battler], MAX_PARTY_SIZE);
    buf = Heap_Alloc(heapID, sizeof(TrainerMonWithMovesAndItem) * MAX_PARTY_SIZE);
    mon = Pokemon_New(heapID);

    Trainer_LoadParty(dto->trainerIDs[battler], buf);
    levelDelta = CalcTrainerLevelDelta(dto, battler, buf, partyReferenceLevel);

    // determine which magic gender-specific modifier to use for the RNG function
    genderMod = TrainerClass_Gender(dto->trainer[battler].header.trainerType) == GENDER_FEMALE
        ? 120
        : 136;

    switch (dto->trainer[battler].header.monDataType) {
    case TRDATATYPE_BASE: {
        TrainerMonBase *trmon = (TrainerMonBase *)buf;
        for (i = 0; i < dto->trainer[battler].header.partySize; i++) {
            u16 species = trmon[i].species & 0x3FF;
            u8 form = (trmon[i].species & 0xFC00) >> TRAINER_MON_FORM_SHIFT;
            u16 newSpecies = Randomizer_TrainerSpecies(species, dto->trainerIDs[battler], dto->trainer[battler].header.trainerType == TRAINER_CLASS_RIVAL, i);

            if (newSpecies != species) {
                species = newSpecies;
                form = 0;
            }

            u8 level = MATH_MIN(trmon[i].level + levelDelta, 100);

            rnd = trmon[i].ivScale + level + species + dto->trainerIDs[battler];
            LCRNG_SetSeed(rnd);

            for (j = 0; j < dto->trainer[battler].header.trainerType; j++) {
                rnd = LCRNG_Next();
            }

            rnd = (rnd << 8) + genderMod;
            ivs = trmon[i].ivScale * MAX_IVS_SINGLE_STAT / MAX_IV_SCALE;

            Pokemon_InitWith(mon, species, level, ivs, TRUE, rnd, OTID_NOT_SHINY, 0);
            Pokemon_SetBallSeal(trmon[i].cbSeal, mon, heapID);
            Pokemon_SetValue(mon, MON_DATA_FORM, &form);
            Party_AddPokemon(dto->parties[battler], mon);
        }

        break;
    }

    case TRDATATYPE_WITH_MOVES: {
        TrainerMonWithMoves *trmon = (TrainerMonWithMoves *)buf;
        for (i = 0; i < dto->trainer[battler].header.partySize; i++) {
            u16 species = trmon[i].species & 0x3FF;
            u8 form = (trmon[i].species & 0xFC00) >> TRAINER_MON_FORM_SHIFT;
            u16 newSpecies = Randomizer_TrainerSpecies(species, dto->trainerIDs[battler], dto->trainer[battler].header.trainerType == TRAINER_CLASS_RIVAL, i);

            if (newSpecies != species) {
                species = newSpecies;
                form = 0;
            }

            u8 level = MATH_MIN(trmon[i].level + levelDelta, 100);

            rnd = trmon[i].ivScale + level + species + dto->trainerIDs[battler];
            LCRNG_SetSeed(rnd);

            for (j = 0; j < dto->trainer[battler].header.trainerType; j++) {
                rnd = LCRNG_Next();
            }

            rnd = (rnd << 8) + genderMod;
            ivs = trmon[i].ivScale * MAX_IVS_SINGLE_STAT / MAX_IV_SCALE;

            Pokemon_InitWith(mon, species, level, ivs, TRUE, rnd, OTID_NOT_SHINY, 0);

            Pokemon_SetBallSeal(trmon[i].cbSeal, mon, heapID);
            Pokemon_SetValue(mon, MON_DATA_FORM, &form);
            Party_AddPokemon(dto->parties[battler], mon);
        }

        break;
    }

    case TRDATATYPE_WITH_ITEM: {
        TrainerMonWithItem *trmon = (TrainerMonWithItem *)buf;
        for (i = 0; i < dto->trainer[battler].header.partySize; i++) {
            u16 species = trmon[i].species & 0x3FF;
            u8 form = (trmon[i].species & 0xFC00) >> TRAINER_MON_FORM_SHIFT;
            u16 newSpecies = Randomizer_TrainerSpecies(species, dto->trainerIDs[battler], dto->trainer[battler].header.trainerType == TRAINER_CLASS_RIVAL, i);

            if (newSpecies != species) {
                species = newSpecies;
                form = 0;
            }

            u8 level = MATH_MIN(trmon[i].level + levelDelta, 100);

            rnd = trmon[i].ivScale + level + species + dto->trainerIDs[battler];
            LCRNG_SetSeed(rnd);

            for (j = 0; j < dto->trainer[battler].header.trainerType; j++) {
                rnd = LCRNG_Next();
            }

            rnd = (rnd << 8) + genderMod;
            ivs = trmon[i].ivScale * MAX_IVS_SINGLE_STAT / MAX_IV_SCALE;

            Pokemon_InitWith(mon, species, level, ivs, TRUE, rnd, OTID_NOT_SHINY, 0);
            Pokemon_SetValue(mon, MON_DATA_HELD_ITEM, &trmon[i].item);
            Pokemon_SetBallSeal(trmon[i].cbSeal, mon, heapID);
            Pokemon_SetValue(mon, MON_DATA_FORM, &form);
            Party_AddPokemon(dto->parties[battler], mon);
        }

        break;
    }

    case TRDATATYPE_WITH_MOVES_AND_ITEM: {
        TrainerMonWithMovesAndItem *trmon = (TrainerMonWithMovesAndItem *)buf;
        for (i = 0; i < dto->trainer[battler].header.partySize; i++) {
            u16 species = trmon[i].species & 0x3FF;
            u8 form = (trmon[i].species & 0xFC00) >> TRAINER_MON_FORM_SHIFT;
            u16 newSpecies = Randomizer_TrainerSpecies(species, dto->trainerIDs[battler], dto->trainer[battler].header.trainerType == TRAINER_CLASS_RIVAL, i);

            if (newSpecies != species) {
                species = newSpecies;
                form = 0;
            }

            u8 level = MATH_MIN(trmon[i].level + levelDelta, 100);

            rnd = trmon[i].ivScale + level + species + dto->trainerIDs[battler];
            LCRNG_SetSeed(rnd);

            for (j = 0; j < dto->trainer[battler].header.trainerType; j++) {
                rnd = LCRNG_Next();
            }

            rnd = (rnd << 8) + genderMod;
            ivs = trmon[i].ivScale * MAX_IVS_SINGLE_STAT / MAX_IV_SCALE;

            Pokemon_InitWith(mon, species, level, ivs, TRUE, rnd, OTID_NOT_SHINY, 0);
            Pokemon_SetValue(mon, MON_DATA_HELD_ITEM, &trmon[i].item);

            Pokemon_SetBallSeal(trmon[i].cbSeal, mon, heapID);
            Pokemon_SetValue(mon, MON_DATA_FORM, &form);
            Party_AddPokemon(dto->parties[battler], mon);
        }

        break;
    }
    }

    LCRNG_SetSeed(oldSeed);

    if (GetTrainerClassLevelBonus(dto->trainer[battler].header.trainerType) == 2) {
        FillGymLeaderParty(dto->parties[battler], mon);
    }

    GiveEmptyHeldItemsBerries(dto->parties[battler]);

    Heap_Free(buf);
    Heap_Free(mon);
}

// Gives every Pokemon without a held item a random berry that is used in battle.
static void GiveEmptyHeldItemsBerries(Party *party)
{
    static const u16 sBerries[] = {
        ITEM_CHERI_BERRY,
        ITEM_CHESTO_BERRY,
        ITEM_PECHA_BERRY,
        ITEM_RAWST_BERRY,
        ITEM_ASPEAR_BERRY,
        ITEM_PERSIM_BERRY,
        ITEM_LUM_BERRY,
        ITEM_ORAN_BERRY,
        ITEM_SITRUS_BERRY,
    };

    for (int i = 0; i < Party_GetCurrentCount(party); i++) {
        Pokemon *mon = Party_GetPokemonBySlotIndex(party, i);

        if (Pokemon_GetValue(mon, MON_DATA_HELD_ITEM, NULL) == ITEM_NONE) {
            u16 item = sBerries[LCRNG_RandMod(NELEMS(sBerries))];
            Pokemon_SetValue(mon, MON_DATA_HELD_ITEM, &item);
        }
    }
}

// Pads a gym leader's party up to six Pokemon using random species at the level of the ace.
static void FillGymLeaderParty(Party *party, Pokemon *mon)
{
    int count = Party_GetCurrentCount(party);

    if (count == 0) {
        return;
    }

    u8 level = 1;
    for (int i = 0; i < count; i++) {
        u8 monLevel = Pokemon_GetValue(Party_GetPokemonBySlotIndex(party, i), MON_DATA_LEVEL, NULL);
        level = MATH_MAX(level, monLevel);
    }

    while (count < MAX_PARTY_SIZE) {
        u16 species = 1 + LCRNG_RandMod(NATIONAL_DEX_COUNT);
        u32 personality = LCRNG_Next() | (LCRNG_Next() << 16);

        Pokemon_InitWith(mon, species, level, MAX_IVS_SINGLE_STAT, TRUE, personality, OTID_NOT_SHINY, 0);
        Party_AddPokemon(party, mon);
        count++;
    }
}

// Returns 0 if the party has no non-egg Pokemon, which disables scaling.
static u8 CalcPartyReferenceLevel(Party *party)
{
    int top[3] = { 0, 0, 0 };
    int count = 0;
    int sum = 0;

    for (int i = 0; i < Party_GetCurrentCount(party); i++) {
        Pokemon *mon = Party_GetPokemonBySlotIndex(party, i);

        if (Pokemon_GetValue(mon, MON_DATA_IS_EGG, NULL)) {
            continue;
        }

        int level = Pokemon_GetValue(mon, MON_DATA_LEVEL, NULL);

        if (level > top[0]) {
            top[2] = top[1];
            top[1] = top[0];
            top[0] = level;
        } else if (level > top[1]) {
            top[2] = top[1];
            top[1] = level;
        } else if (level > top[2]) {
            top[2] = level;
        }
    }

    for (int i = 0; i < 3; i++) {
        if (top[i] > 0) {
            sum += top[i];
            count++;
        }
    }

    if (count == 0) {
        return 0;
    }

    int average = sum / count;
    return (60 * top[0] + 40 * average + 50) / 100;
}

static int GetTrainerClassLevelBonus(int trainerClass)
{
    switch (trainerClass) {
    case TRAINER_CLASS_LEADER_ROARK:
    case TRAINER_CLASS_LEADER_GARDENIA:
    case TRAINER_CLASS_LEADER_MAYLENE:
    case TRAINER_CLASS_LEADER_WAKE:
    case TRAINER_CLASS_LEADER_FANTINA:
    case TRAINER_CLASS_LEADER_BYRON:
    case TRAINER_CLASS_LEADER_CANDICE:
    case TRAINER_CLASS_LEADER_VOLKNER:
        return 2;
    case TRAINER_CLASS_ELITE_FOUR_AARON:
    case TRAINER_CLASS_ELITE_FOUR_BERTHA:
    case TRAINER_CLASS_ELITE_FOUR_FLINT:
    case TRAINER_CLASS_ELITE_FOUR_LUCIAN:
        return 3;
    case TRAINER_CLASS_CHAMPION_CYNTHIA:
        return 5;
    default:
        return 0;
    }
}

static int CalcTrainerLevelDelta(const FieldBattleDTO *dto, int battler, const void *trparty, u8 partyReferenceLevel)
{
    int trainerID = dto->trainerIDs[battler];
    int highest = 0;

    if (partyReferenceLevel == 0
        || trainerID == TRAINER_RIVAL_ROUTE_203_PIPLUP
        || trainerID == TRAINER_RIVAL_ROUTE_203_TURTWIG
        || trainerID == TRAINER_RIVAL_ROUTE_203_CHIMCHAR) {
        return 0;
    }

    for (int i = 0; i < dto->trainer[battler].header.partySize; i++) {
        int level;

        switch (dto->trainer[battler].header.monDataType) {
        case TRDATATYPE_BASE:
            level = ((const TrainerMonBase *)trparty)[i].level;
            break;
        case TRDATATYPE_WITH_MOVES:
            level = ((const TrainerMonWithMoves *)trparty)[i].level;
            break;
        case TRDATATYPE_WITH_ITEM:
            level = ((const TrainerMonWithItem *)trparty)[i].level;
            break;
        default:
            level = ((const TrainerMonWithMovesAndItem *)trparty)[i].level;
            break;
        }

        if (level > highest) {
            highest = level;
        }
    }

    int target = partyReferenceLevel + GetTrainerClassLevelBonus(dto->trainer[battler].header.trainerType);
    return MATH_MAX(target - highest, 0);
}
