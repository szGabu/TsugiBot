// game_kind.cpp - see game_kind.h

#include "tsugibot_common.h"
#include "bot/game_kind.h"

static const GameKindProfile s_profiles[NUM_GAME_KINDS] =
{
	// GAMEKIND_ARENA: keep moving, never sneak, rarely camp
	{
		"arena",
		false,			// allowWalk
		50.0f,			// pathEndWalkRange
		0.0f,			// crouchAndHoldScale
		true,			// alwaysDodge
		true,			// dodgeWhenNotFaced
		true,			// dodgeJumps
		0.2f, 0.6f,		// dodgeIntervalMin/Max
		true,			// keepCombatRangeAllSkills
		0.5f,			// chaseTimeScale
		false,			// pinnedDownRetreat
		5.0f,			// ambushHideChance
		0.2f,			// lowMoraleCampScale
		0.3f,			// sniperCampScale
		false,			// crouchAtHidingSpot
		true,			// scavenge
		true,			// useLongJump
		true,			// useGaussJump
	},

	// GAMEKIND_TACTICAL: the original CS bot numbers
	{
		"tactical",
		true,			// allowWalk
		200.0f,			// pathEndWalkRange
		1.0f,			// crouchAndHoldScale
		false,			// alwaysDodge
		false,			// dodgeWhenNotFaced
		false,			// dodgeJumps
		0.3f, 1.0f,		// dodgeIntervalMin/Max
		false,			// keepCombatRangeAllSkills
		1.0f,			// chaseTimeScale
		true,			// pinnedDownRetreat
		33.3f,			// ambushHideChance
		1.0f,			// lowMoraleCampScale
		1.0f,			// sniperCampScale
		true,			// crouchAtHidingSpot
		false,			// scavenge
		false,			// useLongJump
		false,			// useGaussJump
	},

	// GAMEKIND_COOP: placeholder, plays like Arena until it gets its own tuning
	{
		"coop",
		false,			// allowWalk
		50.0f,			// pathEndWalkRange
		0.0f,			// crouchAndHoldScale
		true,			// alwaysDodge
		true,			// dodgeWhenNotFaced
		true,			// dodgeJumps
		0.2f, 0.6f,		// dodgeIntervalMin/Max
		true,			// keepCombatRangeAllSkills
		0.5f,			// chaseTimeScale
		false,			// pinnedDownRetreat
		5.0f,			// ambushHideChance
		0.2f,			// lowMoraleCampScale
		0.3f,			// sniperCampScale
		false,			// crouchAtHidingSpot
		true,			// scavenge
		true,			// useLongJump
		true,			// useGaussJump
	},
};

// Known game dirs. Anything not listed plays as Arena.
struct GameDirKind
{
	const char *gameDir;
	GameKind kind;
};

static const GameDirKind s_gameDirs[] =
{
	{ "valve",		GAMEKIND_ARENA },		// Half-Life Deathmatch
	{ "gearbox",	GAMEKIND_ARENA },		// Opposing Force
	{ "ag",			GAMEKIND_ARENA },		// Adrenaline Gamer
	{ "dmc",		GAMEKIND_ARENA },		// Deathmatch Classic
	{ "cstrike",	GAMEKIND_TACTICAL },	// Counter-Strike
	{ "czero",		GAMEKIND_TACTICAL },	// Condition Zero
	{ "dod",		GAMEKIND_TACTICAL },	// Day of Defeat
	{ "svencoop",	GAMEKIND_COOP },		// Sven Co-op
};

static const GameKind DEFAULT_GAME_KIND = GAMEKIND_ARENA;

static GameKind s_kind = DEFAULT_GAME_KIND;
static bool s_resolved = false;
static char s_lastSetting[32] = {};

static bool ParseKind(const char *str, GameKind *kind)
{
	for (int i = 0; i < NUM_GAME_KINDS; i++)
	{
		if (!Q_stricmp(str, s_profiles[i].name))
		{
			*kind = (GameKind)i;
			return true;
		}
	}

	return false;
}

void UpdateGameKind()
{
	const char *setting = cv_bot_gamekind.string ? cv_bot_gamekind.string : "auto";

	// only re-evaluate when the cvar changed
	if (s_resolved && !Q_strcmp(setting, s_lastSetting))
		return;

	Q_strncpy(s_lastSetting, setting, sizeof(s_lastSetting) - 1);
	s_lastSetting[sizeof(s_lastSetting) - 1] = '\0';

	GameKind kind = DEFAULT_GAME_KIND;
	const char *reason;

	if (ParseKind(setting, &kind))
	{
		reason = "set by tsugibot_gamekind";
	}
	else
	{
		if (Q_stricmp(setting, "auto") && setting[0] != '\0')
			CONSOLE_ECHO("[TSUGIBOT] Unknown tsugibot_gamekind '%s' (use auto, arena, tactical or coop), using auto.\n", setting);

		char gd[256] = {};
		GET_GAME_DIR(gd);

		// some engines report a full path: keep the last component
		const char *dir = gd;
		for (const char *c = gd; *c; c++)
		{
			if (*c == '/' || *c == '\\')
				dir = c + 1;
		}

		kind = DEFAULT_GAME_KIND;
		reason = "unknown game, default";
		bool found = false;

		for (size_t i = 0; i < ARRAYSIZE(s_gameDirs); i++)
		{
			if (!Q_stricmp(dir, s_gameDirs[i].gameDir))
			{
				kind = s_gameDirs[i].kind;
				reason = "detected from game dir";
				found = true;
				break;
			}
		}

		if (!found)
			CONSOLE_ECHO("[TSUGIBOT] Game '%s' is not in the game kind table.\n", dir);
	}

	if (!s_resolved || kind != s_kind)
		CONSOLE_ECHO("[TSUGIBOT] Game kind: %s (%s).\n", s_profiles[kind].name, reason);

	s_kind = kind;
	s_resolved = true;
}

GameKind GetGameKind()
{
	return s_kind;
}

const GameKindProfile &TheGameKind()
{
	return s_profiles[s_kind];
}
