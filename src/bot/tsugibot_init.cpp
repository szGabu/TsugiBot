// tsugibot_init.cpp - console variables and bot initialization.
// Ported from ReGameDLL_CS dlls/bot/cs_bot_init.cpp.
//
// Every cvar is registered as "tsugibot_*" so the plugin can sit next to a game
// DLL that has its own "bot_*" cvars (Counter-Strike, Condition Zero...).

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"

cvar_t cv_bot_traceview            = { "tsugibot_traceview", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_stop                 = { "tsugibot_stop", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_show_nav             = { "tsugibot_show_nav", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_show_danger          = { "tsugibot_show_danger", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_nav_edit             = { "tsugibot_nav_edit", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_nav_zdraw            = { "tsugibot_nav_zdraw", "4", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_walk                 = { "tsugibot_walk", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_difficulty           = { "tsugibot_difficulty", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_debug                = { "tsugibot_debug", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_quicksave            = { "tsugibot_quicksave", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_quota                = { "tsugibot_quota", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_quota_mode           = { "tsugibot_quota_mode", "normal", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_prefix               = { "tsugibot_prefix", "", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_allow_rogues         = { "tsugibot_allow_rogues", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_join_after_player    = { "tsugibot_join_after_player", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_auto_vacate          = { "tsugibot_auto_vacate", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_zombie               = { "tsugibot_zombie", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_join_delay           = { "tsugibot_join_delay", "0", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_freeze               = { "tsugibot_freeze", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_mimic                = { "tsugibot_mimic", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_mimic_yaw_offset     = { "tsugibot_mimic_yaw_offset", "0", 0, 0.0f, nullptr };
cvar_t cv_bot_auto_generate        = { "tsugibot_auto_generate", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_gamekind             = { "tsugibot_gamekind", "auto", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_longjump             = { "tsugibot_longjump", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_gaussjump            = { "tsugibot_gaussjump", "1", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_bot_profile_db           = { "tsugibot_profile_db", "addons/tsugibot/BotProfile.db", FCVAR_SERVER, 0.0f, nullptr };
cvar_t cv_tsugibot_version            = { "tsugibot_version", TSUGIBOT_VERSION, FCVAR_SERVER, 0.0f, nullptr };

static cvar_t *s_botCVars[] =
{
	&cv_bot_traceview, &cv_bot_stop, &cv_bot_show_nav, &cv_bot_show_danger, &cv_bot_nav_edit,
	&cv_bot_nav_zdraw, &cv_bot_walk, &cv_bot_difficulty, &cv_bot_debug, &cv_bot_quicksave,
	&cv_bot_quota, &cv_bot_quota_mode, &cv_bot_prefix, &cv_bot_allow_rogues, &cv_bot_join_after_player,
	&cv_bot_auto_vacate, &cv_bot_zombie, &cv_bot_join_delay, &cv_bot_freeze,
	&cv_bot_mimic, &cv_bot_mimic_yaw_offset, &cv_bot_auto_generate, &cv_bot_gamekind, &cv_bot_longjump, &cv_bot_gaussjump, &cv_bot_profile_db, &cv_tsugibot_version,
};

// the engine's copy of each cvar above
static cvar_t *s_engineCVars[ARRAYSIZE(s_botCVars)];

void Bot_RegisterCVars()
{
	for (size_t i = 0; i < ARRAYSIZE(s_botCVars); i++)
	{
		CVAR_REGISTER(s_botCVars[i]);

		// Metamod registers its own copy of a plugin's cvar with the engine
		// (so it survives plugin reloads): look up the one that is really used.
		s_engineCVars[i] = CVAR_GET_POINTER(s_botCVars[i]->name);
	}

	Bot_SyncCVars();
}

// Copy the live values into our cvar_t structs, so the AI code can read them directly
void Bot_SyncCVars()
{
	for (size_t i = 0; i < ARRAYSIZE(s_botCVars); i++)
	{
		cvar_t *live = s_engineCVars[i];
		if (!live || live == s_botCVars[i])
			continue;

		s_botCVars[i]->value = live->value;
		s_botCVars[i]->string = live->string;
	}
}

// Constructor
CTsugiBot::CTsugiBot()
{
	m_name[0] = '\0';
	m_state = nullptr;
	m_isAttacking = false;
	m_respawnPressTimestamp = 0.0f;
	m_wasAlive = false;
	m_pathLength = 0;
	m_pathLadder = nullptr;
	m_pathLift = -1;
	m_liftButton = nullptr;
	m_liftTimestampLift = -1;
	m_liftActiveTimestamp = 0.0f;
	for (int i = 0; i < MAX_AVOIDED_LIFTS; i++)
		m_avoidedLift[i].lift = -1;
	m_currentArea = nullptr;
	m_lastKnownArea = nullptr;
}

// Prepare bot for action
bool CTsugiBot::Initialize(const BotProfile *profile, edict_t *pEdict)
{
	// extend
	CBot::Initialize(profile, pEdict);

	m_morale = POSITIVE;		// joining the game makes everyone a little happy
	m_combatRange = RANDOM_FLOAT(325, 425);

	Q_strlcpy(m_name, STRING(pev->netname));

	ResetValues();
	return true;
}

// Reset internal data to initial state
void CTsugiBot::ResetValues()
{
	m_avoid = nullptr;
	m_avoidTimestamp = 0.0f;

	m_hurryTimer.Invalidate();

	m_isStuck = false;
	m_stuckTimestamp = 0.0f;
	m_wiggleTimestamp = 0.0f;
	m_stuckJumpTimestamp = 0.0f;

	m_pathLength = 0;
	m_pathIndex = 0;
	m_areaEnteredTimestamp = 0.0f;
	m_currentArea = nullptr;
	m_lastKnownArea = nullptr;

	m_isEnemySniperVisible = false;
	m_sawEnemySniperTimer.Invalidate();

	m_avoidFriendTimer.Invalidate();
	m_isFriendInTheWay = false;
	m_isWaitingBehindFriend = false;

	m_disposition = ENGAGE_AND_INVESTIGATE;

	m_enemy = nullptr;

	m_nearbyEnemyCount = 0;
	m_enemyPlace = 0;
	m_nearbyFriendCount = 0;
	m_closestVisibleFriend = nullptr;
	m_closestVisibleHumanFriend = nullptr;

	for (unsigned int w = 0; w < ARRAYSIZE(m_watchInfo); w++)
	{
		m_watchInfo[w].timestamp = 0.0f;
		m_watchInfo[w].isEnemy = false;
	}

	m_isEnemyVisible = false;
	m_visibleEnemyParts = NONE;
	m_lastSawEnemyTimestamp = 0.0f;
	m_firstSawEnemyTimestamp = 0.0f;
	m_currentEnemyAcquireTimestamp = 0.0f;
	m_isLastEnemyDead = true;
	m_attacker = nullptr;
	m_attackedTimestamp = 0.0f;
	m_enemyDeathTimestamp = 0.0f;
	m_lastVictimID = 0;
	m_isAimingAtEnemy = false;
	m_isRapidFiring = false;
	m_fireWeaponTimestamp = 0.0f;
	m_chargeStartTime = 0.0f;
	m_chargeWeaponId = 0;
	m_isChargeWallShot = false;
	m_isVentingCharge = false;
	m_equipTimer.Invalidate();

	m_isFollowing = false;
	m_leader = nullptr;
	m_followTimestamp = 0.0f;
	m_allowAutoFollowTime = 0.0f;

	m_enemyQueueIndex = 0;
	m_enemyQueueCount = 0;
	m_enemyQueueAttendIndex = 0;

	m_lookAroundStateTimestamp = 0.0f;
	m_inhibitLookAroundTimestamp = 0.0f;

	m_lookPitch = 0.0f;
	m_lookPitchVel = 0.0f;
	m_lookYaw = 0.0f;
	m_lookYawVel = 0.0f;

	m_aimOffsetTimestamp = 0.0f;
	m_aimSpreadTimestamp = 0.0f;
	m_lookAtSpotState = NOT_LOOKING_AT_SPOT;
	m_lookAtDesc = nullptr;

	m_spotEncounter = nullptr;
	m_spotCheckTimestamp = 0.0f;
	m_peripheralTimestamp = 0.0f;

	m_avgVelIndex = 0;
	m_avgVelCount = 0;

	m_lastOrigin = pev ? pev->origin : Vector(0, 0, 0);

	m_noisePosition = Vector(0, 0, 0);
	m_noiseTimestamp = 0.0f;
	m_noiseCheckTimestamp = 0.0f;
	m_noiseArea = nullptr;
	m_isNoiseTravelRangeChecked = false;

	m_stateTimestamp = 0.0f;
	m_task = SEEK_AND_DESTROY;
	m_taskEntity = nullptr;

	m_approachPointCount = 0;
	m_approachPointViewPosition = Vector(0, 0, 0);

	m_checkedHidingSpotCount = 0;
	m_isJumpCrouching = false;

	m_nextLongJumpTimestamp = 0.0f;
	m_nextLongJumpCheckTimestamp = 0.0f;
	m_longJumpSide = (entindex() & 1) ? 1 : -1;
	m_longJumpPathIndex = -1;
	m_longJumpPathArea = nullptr;

	m_isGaussJumpCharging = false;
	m_gaussJumpChargeTime = 0.0f;
	m_gaussJumpAmmo = 0;
	m_nextGaussJumpTimestamp = 0.0f;

	StandUp();
	Run();
	m_mustRunTimer.Invalidate();
	m_repathTimer.Invalidate();
	m_pathLadder = nullptr;
	m_pathLift = -1;
	m_liftButton = nullptr;
	m_liftTimestampLift = -1;
	for (int i = 0; i < MAX_AVOIDED_LIFTS; i++)
		m_avoidedLift[i].lift = -1;

	m_huntState.ClearHuntArea();

	// IsRogue() randomly changes this
	m_isRogue = false;

	m_surpriseDelay = 0.0f;
	m_surpriseTimestamp = 0.0f;

	m_goalEntity = nullptr;

	for (int i = 0; i < MAX_ENEMY_QUEUE; i++)
	{
		m_enemyQueue[i].player = nullptr;
		m_enemyQueue[i].isReloading = false;
	}

	// start in idle state
	StopAttacking();
	Idle();
}

// Called when bot is placed in map, and every time it respawns.
void CTsugiBot::SpawnBot()
{
	TheTsugiBots()->LoadNavigationMap();
	ResetValues();

	Q_strlcpy(m_name, STRING(pev->netname));

	// pick our weapon of choice right away
	EquipBestWeapon(MUST_EQUIP);
}

void CTsugiBot::Disconnect()
{
	m_state = nullptr;
}
