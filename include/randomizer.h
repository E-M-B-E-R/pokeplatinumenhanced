#ifndef POKEPLATINUM_RANDOMIZER_H
#define POKEPLATINUM_RANDOMIZER_H

#include <nitro.h>

BOOL Randomizer_IsLegendary(u16 species);

/**
 * @brief Picks a random non-legendary species for a wild encounter.
 */
u8 Randomizer_ExtraEncounterTimeMask(int mapID, int extraIdx);
u16 Randomizer_RandomWildSpecies(u16 species, int mapID, BOOL sinnohOnly);

/**
 * @brief Deterministically replaces a trainer's Pokemon species. Legendaries and
 * the rival's starter line are left untouched.
 */
u16 Randomizer_TrainerSpecies(u16 species, int trainerID, int trainerClass, int slot);

/**
 * @brief Picks a random held item for a wild Pokemon. Never returns mail.
 */
u16 Randomizer_RandomHeldItem(void);

/**
 * @brief Maps a found item to its shuffled replacement within the same pocket.
 */
u16 Randomizer_ShuffleFoundItem(u16 item);

/**
 * @brief Rewrites a level-up learnset in place: four random level 1 moves,
 * followed by random moves at the original levels.
 */
void Randomizer_RandomizeLearnset(int narcIndex, u16 *learnset);

#endif // POKEPLATINUM_RANDOMIZER_H
