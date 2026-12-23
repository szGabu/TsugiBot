// game_kind.h - classifies the running mod into a "game kind" that tunes how
// the bots move and fight.
//
// The CS bot AI was written for a slow, tactical game: walk near goals, sneak
// with a knife, crouch behind cover, camp when morale is low. Half-Life
// deathmatch and its offspring play very differently, so instead of checking
// for individual mods, each mod maps to a game kind and the AI reads its
// tuning from the kind's profile.

#ifndef GAME_KIND_H
#define GAME_KIND_H

enum GameKind
{
	GAMEKIND_ARENA,			// fast paced deathmatch (HLDM, Opposing Force, ...)
	GAMEKIND_TACTICAL,		// slow, cautious play: the original CS bot behavior
	GAMEKIND_COOP,			// cooperative play against monsters (placeholder, plays as Arena for now)

	NUM_GAME_KINDS
};

// Everything the AI tunes per game kind
struct GameKindProfile
{
	const char *name;

	// movement
	bool allowWalk;					// if false, Walk() runs instead (no sneaking or slowing down)
	float pathEndWalkRange;			// slow down this close to the end of a path, to hit the goal

	// attacking
	float crouchAndHoldScale;		// scales the chance to crouch and hold still while attacking
	bool alwaysDodge;				// always strafe while attacking, regardless of skill
	bool dodgeWhenNotFaced;			// keep dodging even when the enemy looks away
	bool dodgeJumps;				// jumping is part of every dodge choice, not only the first one
	float dodgeIntervalMin;			// how long a dodge direction is held
	float dodgeIntervalMax;
	bool keepCombatRangeAllSkills;	// every bot moves to its combat range, not only low skill ones
	float chaseTimeScale;			// scales how long to wait for a lost enemy before chasing it
	bool pinnedDownRetreat;			// retreat after a long fight ("pinned down")

	// hiding and camping
	float ambushHideChance;			// chance to hide in ambush when the enemy breaks line of sight
	float lowMoraleCampScale;		// scales the chance to hold position when morale is low
	float sniperCampScale;			// scales the chance to camp with a sniper rifle
	bool crouchAtHidingSpot;		// crouch when reaching (or near) a hiding spot

	// items
	bool scavenge;					// collect items and use wall chargers between fights

	// long jump module
	bool useLongJump;				// bots carrying it long jump while moving and in combat

	// gauss
	bool useGaussJump;				// hunting bots let the kick of a charged gauss shot throw them down their path
};

// Re-evaluate the game kind from tsugibot_gamekind and the game dir.
// Cheap when nothing changed; logs the result when the kind changes.
void UpdateGameKind();

GameKind GetGameKind();
const GameKindProfile &TheGameKind();

#endif // GAME_KIND_H
