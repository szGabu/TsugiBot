// tsugibot_manager.cpp - owns the bots and the nav mesh.
// Ported from ReGameDLL_CS dlls/bot/cs_bot_manager.cpp and
// game_shared/bot/bot_manager.cpp, without the CS scenario logic.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"
#include "bot/monster_awareness.h"
#include "bot/player_appearance.h"

CTsugiBotManager *g_pTsugiBotManager = nullptr;

// ---------------------------------------------------------------------------
// Glue used by the nav code and the message tracker
// ---------------------------------------------------------------------------
void NavNotifyDestroy(NavNotifyDestroyType navNotifyType, void *dead)
{
	if (TheTsugiBots())
		TheTsugiBots()->OnDestroyNavDataNotify(navNotifyType, dead);
}

Place GetNavEditPlace()
{
	return TheTsugiBots() ? TheTsugiBots()->GetNavPlace() : UNDEFINED_PLACE;
}

void SetNavEditPlace(Place place)
{
	if (TheTsugiBots())
		TheTsugiBots()->SetNavPlace(place);
}

const char *GetNavEditPlaceName()
{
	const char *name = TheNavAreaGrid.IDToName(GetNavEditPlace());
	return name ? name : "";
}

void TsugiBots_OnDeathMsg(int killerIndex, int victimIndex)
{
	if (TheTsugiBots())
		TheTsugiBots()->OnDeathMsg(killerIndex, victimIndex);
}

// ---------------------------------------------------------------------------
// CTsugiBotManager
// ---------------------------------------------------------------------------
CTsugiBotManager::CTsugiBotManager()
{
	for (int i = 0; i < 33; i++)
		m_bots[i] = nullptr;

	memset(m_track, 0, sizeof(m_track));

	m_isMapDataLoaded = false;
	m_isAnalysisRequested = false;
	m_bServerActive = false;
	m_autoGenerateChecked = false;
	m_editCmd = EDIT_NONE;
	m_navPlace = UNDEFINED_PLACE;
	m_flNextCVarCheck = 0.0f;
	m_lastFrameTime = 0.0f;
	m_lastSeenEnemyTimestamp = -9999.9f;
	m_serverActiveTimestamp = 0.0f;

	InitBotTrig();

	TheBotProfiles = new BotProfileManager;
}

CTsugiBotManager::~CTsugiBotManager()
{
	for (int i = 0; i < 33; i++)
	{
		delete m_bots[i];
		m_bots[i] = nullptr;
	}

	DestroyNavigationMap();

	delete TheBotProfiles;
	TheBotProfiles = nullptr;
}

CTsugiBot *CTsugiBotManager::GetBotByIndex(int playerIndex) const
{
	if (playerIndex < 1 || playerIndex > 32)
		return nullptr;

	return m_bots[playerIndex];
}

CTsugiBot *CTsugiBotManager::GetBot(const edict_t *pPlayer) const
{
	if (!pPlayer)
		return nullptr;

	return GetBotByIndex(ENTINDEX(pPlayer));
}

const char *CTsugiBotManager::GetNavMapFilename() const
{
	static char filename[256];

	char gd[64] = {};
	GET_GAME_DIR(gd);

	Q_snprintf(filename, sizeof(filename), "%s/maps/%s.nav", gd, STRING(gpGlobals->mapname));
	return filename;
}

void CTsugiBotManager::ServerActivate()
{
	m_isMapDataLoaded = false;
	m_isAnalysisRequested = false;
	m_autoGenerateChecked = false;
	m_editCmd = EDIT_NONE;
	m_lastSeenEnemyTimestamp = -9999.9f;
	m_serverActiveTimestamp = gpGlobals->time;
	m_lastFrameTime = gpGlobals->time;
	m_flNextCVarCheck = 0.0f;

	memset(m_track, 0, sizeof(m_track));

	EditNavAreasReset();
	TheBotWeapons.Reset();

	TheBotProfiles->Init(cv_bot_profile_db.string);
	PlayerAppearance_Reset();

	UpdateGameKind();
	Monsters_ServerActivate();

	LoadNavigationMap();

	m_bServerActive = true;
}

void CTsugiBotManager::ServerDeactivate()
{
	m_bServerActive = false;
	m_generator.Abort();
	Monsters_ServerDeactivate();

	// the bots are rebuilt from scratch on the next map (fake clients that
	// survive the level change are picked up again in StartFrame)
	for (int i = 1; i <= 32; i++)
	{
		if (m_bots[i])
		{
			m_bots[i]->Disconnect();
			delete m_bots[i];
			m_bots[i] = nullptr;
		}
	}

	DestroyNavigationMap();
	m_isMapDataLoaded = false;
}

void CTsugiBotManager::ClientPutInServer(edict_t *pPlayer)
{
	int index = ENTINDEX(pPlayer);
	if (index >= 1 && index <= 32)
		memset(&m_track[index], 0, sizeof(m_track[index]));
}

void CTsugiBotManager::ClientDisconnect(edict_t *pPlayer)
{
	int index = ENTINDEX(pPlayer);
	if (index < 1 || index > 32)
		return;

	if (m_bots[index])
	{
		m_bots[index]->Disconnect();
		delete m_bots[index];
		m_bots[index] = nullptr;
	}

	memset(&m_track[index], 0, sizeof(m_track[index]));

	TheBotWeapons.GetState(index)->Reset();
}

bool CTsugiBotManager::LoadNavigationMap()
{
	// check if the map data is already loaded
	if (m_isMapDataLoaded)
		return false;

	m_isMapDataLoaded = true;

	// Clear navigation map data from previous map
	DestroyNavigationMap();

	// Try to load the map's navigation file
	NavErrorType navStatus = ::LoadNavigationMap();
	if (navStatus != NAV_OK)
	{
		switch (navStatus)
		{
		case NAV_CANT_ACCESS_FILE:
			CONSOLE_ECHO("[TSUGIBOT] No navigation file for '%s' yet. Use 'tsugibot_nav_generate' (or add a bot) to build one.\n", STRING(gpGlobals->mapname));
			break;
		case NAV_INVALID_FILE:
			CONSOLE_ECHO("[TSUGIBOT] ERROR: Invalid navigation file format for '%s'.\n", STRING(gpGlobals->mapname));
			break;
		case NAV_BAD_FILE_VERSION:
			CONSOLE_ECHO("[TSUGIBOT] ERROR: Bad navigation file version for '%s'.\n", STRING(gpGlobals->mapname));
			break;
		case NAV_CORRUPT_DATA:
			CONSOLE_ECHO("[TSUGIBOT] ERROR: Corrupted navigation data for '%s'.\n", STRING(gpGlobals->mapname));
			break;
		default:
			break;
		}

		return false;
	}

	CONSOLE_ECHO("[TSUGIBOT] Loaded navigation mesh for '%s': %d areas, %d hiding spots, %d ladders.\n",
		STRING(gpGlobals->mapname), (int)TheNavAreaList.size(), (int)TheHidingSpotList.size(), (int)TheNavLadderList.size());

	// link the floors that lifts connect
	TheLifts.Build();

	// block the ways through doors that never open (after the lifts: those aren't doors)
	TheDoors.Build();

	// find out where each item can be picked up from (after the doors: not from behind a sealed one)
	TheItems.Build();

	return true;
}

void CTsugiBotManager::GenerateNavigationMap()
{
	if (m_generator.IsActive())
	{
		CONSOLE_ECHO("[TSUGIBOT] The navigation mesh is already being generated.\n");
		return;
	}

	// bots can't use the mesh while it is rebuilt
	for (int i = 1; i <= 32; i++)
	{
		if (m_bots[i])
			m_bots[i]->DestroyPath();
	}

	m_generator.Start();
}

void CTsugiBotManager::AnalysisCompleted()
{
	m_isMapDataLoaded = false;
	m_isAnalysisRequested = false;

	// Reload the navigation map from the file, so it is exactly what the next map load will see
	LoadNavigationMap();

	for (int i = 1; i <= 32; i++)
	{
		if (m_bots[i])
			m_bots[i]->Idle();
	}
}

void CTsugiBotManager::OnDestroyNavDataNotify(NavNotifyDestroyType navNotifyType, void *dead)
{
	for (int i = 1; i <= 32; i++)
	{
		// Notify the bot about the destroyed nav data
		if (m_bots[i])
			m_bots[i]->OnDestroyNavDataNotify(navNotifyType, dead);
	}
}

void CTsugiBotManager::OnFreeEntPrivateData(edict_t *pEntity)
{
	// EntityHandle protects us from stale entities; nothing to do
}

// A bot bumped into something (or something bumped into it)
void CTsugiBotManager::OnTouch(edict_t *pTouched, edict_t *pOther)
{
	CTsugiBot *pBot = GetBot(pTouched);
	if (pBot && pBot->IsAlive())
		pBot->OnTouch(pOther);
}

// Invoked when event occurs in the game (some events have NULL entity).
void CTsugiBotManager::OnEvent(GameEventType event, edict_t *pEntity, edict_t *pOther)
{
	for (int i = 1; i <= 32; i++)
	{
		CTsugiBot *pBot = m_bots[i];
		if (!pBot)
			continue;

		// do not send self-generated event
		if (pEntity == pBot->edict() && event != EVENT_PLAYER_DIED)
			continue;

		pBot->OnEvent(event, pEntity, pOther);
	}
}

unsigned int CTsugiBotManager::GetPlayerPriority(edict_t *pPlayer) const
{
	const unsigned int lowestPriority = 0xFFFFFFFF;

	if (!pPlayer || !(pPlayer->v.flags & (FL_CLIENT | FL_FAKECLIENT)))
		return lowestPriority;

	CTsugiBot *pBot = GetBot(pPlayer);

	// human players have highest priority
	if (!pBot)
		return 0;

	// everyone else is ranked by their unique ID (which cannot be zero)
	return 1 + pBot->GetID();
}

// ---------------------------------------------------------------------------
// Turning engine notifications into bot events
// ---------------------------------------------------------------------------
static edict_t *ResolveAttacker(edict_t *pInflictor)
{
	if (FNullEnt(pInflictor))
		return nullptr;

	if (pInflictor->v.flags & (FL_CLIENT | FL_FAKECLIENT))
		return pInflictor;

	// a monster's bite, claw or gun
	if (IsMonsterEdict(pInflictor))
		return pInflictor;

	// projectiles, grenades and the like remember who fired them
	edict_t *pOwner = pInflictor->v.owner;
	if (!FNullEnt(pOwner) && ((pOwner->v.flags & (FL_CLIENT | FL_FAKECLIENT)) || IsMonsterEdict(pOwner)))
		return pOwner;

	return nullptr;
}

void CTsugiBotManager::OnDeathMsg(int killerIndex, int victimIndex)
{
	if (victimIndex < 1 || victimIndex > 32)
		return;

	m_track[victimIndex].lastKiller = UTIL_PlayerEdictByIndex(killerIndex);
	m_track[victimIndex].lastKillerTimestamp = gpGlobals->time;
}

void CTsugiBotManager::OnEmitSound(edict_t *pEntity, const char *sample, float volume)
{
	if (!m_bServerActive || FNullEnt(pEntity) || !sample)
		return;

	bool isPlayer = (pEntity->v.flags & (FL_CLIENT | FL_FAKECLIENT)) != 0;

	if (isPlayer)
	{
		if (!Q_strnicmp(sample, "weapons/", 8))
		{
			if (Q_strstr(sample, "reload") || Q_strstr(sample, "_clipin") || Q_strstr(sample, "_clipout"))
				OnEvent(EVENT_WEAPON_RELOADED, pEntity);
			else if (Q_strstr(sample, "dryfire"))
				OnEvent(EVENT_WEAPON_FIRED_ON_EMPTY, pEntity);
			else
				OnEvent(EVENT_WEAPON_FIRED, pEntity);
		}

		return;
	}

	// monsters: gunfire and attacks are loud, the rest (alert, idle, pain) less so
	if (IsMonsterAlive(pEntity))
	{
		if (!Q_strnicmp(sample, "weapons/", 8) || Q_strstr(sample, "fire") || Q_strstr(sample, "shot") ||
			Q_strstr(sample, "shoot") || Q_strstr(sample, "mgun") || Q_strstr(sample, "attack"))
			OnEvent(EVENT_MONSTER_FIRED, pEntity);
		else if (volume >= 0.5f)
			OnEvent(EVENT_MONSTER_NOISE, pEntity);

		return;
	}

	edict_t *pOwner = ResolveAttacker(pEntity);

	// explosions (HL grenades, rockets, satchels play "weapons/debris*" or "*explode*")
	if (Q_strstr(sample, "explode") || !Q_strnicmp(sample, "weapons/debris", 14))
	{
		if (pOwner)
			OnEvent(EVENT_HE_GRENADE_EXPLODED, pOwner, pEntity);
		return;
	}

	if (Q_strstr(sample, "grenade_hit") || Q_strstr(sample, "bounce"))
	{
		if (pOwner)
			OnEvent(EVENT_GRENADE_BOUNCED, pOwner, pEntity);
		return;
	}

	if (!Q_strnicmp(sample, "doors/", 6))
	{
		OnEvent(EVENT_DOOR, pEntity);
		return;
	}

	if (!Q_strnicmp(sample, "debris/bust", 11))
	{
		if (Q_strstr(sample, "glass"))
			OnEvent(EVENT_BREAK_GLASS, pEntity);
		else if (Q_strstr(sample, "crate") || Q_strstr(sample, "wood"))
			OnEvent(EVENT_BREAK_WOOD, pEntity);
		else if (Q_strstr(sample, "metal"))
			OnEvent(EVENT_BREAK_METAL, pEntity);
		else if (Q_strstr(sample, "flesh"))
			OnEvent(EVENT_BREAK_FLESH, pEntity);
		else
			OnEvent(EVENT_BREAK_CONCRETE, pEntity);
	}
}

// Client-side weapon effects (HL25 and most mods) are triggered through
// "playback events": the invoker is the player that fired.
void CTsugiBotManager::OnPlaybackEvent(edict_t *pInvoker)
{
	if (!m_bServerActive || FNullEnt(pInvoker))
		return;

	if (!(pInvoker->v.flags & (FL_CLIENT | FL_FAKECLIENT)))
		return;

	// these events don't tell us what they are: only weapons fire them while attacking
	if (!(pInvoker->v.button & (IN_ATTACK | IN_ATTACK2)))
		return;

	OnEvent(EVENT_WEAPON_FIRED, pInvoker);
}

void CTsugiBotManager::UpdatePlayerTracking()
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		PlayerTrack *track = &m_track[i];
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);

		if (!pPlayer)
		{
			track->wasAlive = false;
			continue;
		}

		bool isAlive = IsPlayerAlive(pPlayer);
		CTsugiBot *pBot = m_bots[i];

		if (track->wasAlive && !isAlive)
		{
			// died
			edict_t *pKiller = nullptr;
			if (track->lastKiller && gpGlobals->time - track->lastKillerTimestamp < 1.0f)
				pKiller = track->lastKiller;
			else
				pKiller = ResolveAttacker(pPlayer->v.dmg_inflictor);

			if (pKiller == pPlayer)
				pKiller = nullptr;

			if (pBot)
				pBot->OnKilled(pKiller);

			OnEvent(EVENT_PLAYER_DIED, pPlayer, pKiller);
		}
		else if (!track->wasAlive && isAlive)
		{
			// spawned
			track->lastHealth = pPlayer->v.health;
			track->wasOnGround = true;

			if (pBot)
				pBot->Spawn();

			OnEvent(EVENT_PLAYER_SPAWNED, pPlayer);
		}
		else if (isAlive)
		{
			// hurt
			if (pPlayer->v.health < track->lastHealth)
			{
				float damage = track->lastHealth - pPlayer->v.health;
				edict_t *pAttacker = ResolveAttacker(pPlayer->v.dmg_inflictor);

				// a monster that hurts a player is hostile
				if (IsMonsterEdict(pAttacker))
					Monsters_OnPlayerHurt(pAttacker, pPlayer);

				if (pBot)
					pBot->OnTakeDamage(pAttacker, damage);

				OnEvent(EVENT_PLAYER_TOOK_DAMAGE, pPlayer, pAttacker);
			}

			bool onGround = (pPlayer->v.flags & FL_ONGROUND) != 0;

			// footsteps: running on the ground is audible
			const float footstepSpeed = 150.0f;
			if (onGround && !(pPlayer->v.flags & FL_DUCKING) && pPlayer->v.velocity.Length2D() > footstepSpeed &&
				gpGlobals->time >= track->nextFootstepTimestamp)
			{
				track->nextFootstepTimestamp = gpGlobals->time + 0.3f;
				OnEvent(EVENT_PLAYER_FOOTSTEP, pPlayer);
			}

			// jumping
			if (track->wasOnGround && !onGround && pPlayer->v.velocity.z > 100.0f && pPlayer->v.movetype == MOVETYPE_WALK)
				OnEvent(EVENT_PLAYER_JUMPED, pPlayer);

			// landing hard
			const float fallPunchThreshold = 350.0f;
			if (!track->wasOnGround && onGround && track->fallVelocity > fallPunchThreshold)
				OnEvent(EVENT_PLAYER_LANDED_FROM_HEIGHT, pPlayer);

			track->fallVelocity = onGround ? 0.0f : -pPlayer->v.velocity.z;
			track->wasOnGround = onGround;
		}

		track->wasAlive = isAlive;
		track->lastHealth = pPlayer->v.health;
	}
}

// ---------------------------------------------------------------------------
// Frame update
// ---------------------------------------------------------------------------
void CTsugiBotManager::StartFrame()
{
	if (!m_bServerActive)
		return;

	// building the nav mesh takes over the server until it is done
	if (m_generator.IsActive())
	{
		m_generator.Update();
		return;
	}

	// pick up fake clients of ours that survived a level change
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		if (m_bots[i])
			continue;

		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || !IsPlayerBot(pPlayer))
			continue;

		const char *tag = INFOKEY_VALUE(GET_INFOKEYBUFFER(pPlayer), (char *)"*tsugibot");
		if (!tag || Q_strcmp(tag, "1"))
			continue;

		const BotProfile *profile = TheBotProfiles->GetProfile(GetPlayerName(pPlayer));
		if (!profile)
			profile = TheBotProfiles->GetGenericProfile(GetDifficultyLevel());

		CTsugiBot *pBot = new CTsugiBot;
		pBot->Initialize(profile, pPlayer);
		m_bots[i] = pBot;
	}

	Monsters_Update();
	UpdatePlayerTracking();

	// a sealed door that opened after all
	TheDoors.Update();

	MonitorBotCVars();

	// Game time since the previous frame. A map change resets the clock, and
	// after a hitch don't make the bots catch up on more than a quarter second.
	float frameDelta = gpGlobals->time - m_lastFrameTime;
	m_lastFrameTime = gpGlobals->time;
	frameDelta = Q_clamp(frameDelta, 0.0f, 0.25f);

	// Process each active bot. Bots think at a fixed rate: each frame adds
	// its duration to the bot, which runs as many ticks as it is owed.
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		CTsugiBot *pBot = m_bots[i];
		if (!pBot)
			continue;

		if (!IsPlayerConnected(pBot->edict()))
			continue;

		pBot->AddFrameTime(frameDelta);

		bool didTick = false;
		while (pBot->NextThinkTick())
		{
			if (pBot->IsAlive())
				pBot->BotThink();
			else
				pBot->DeadUpkeep();

			didTick = true;
		}

		if (didTick)
			pBot->JitterThinkTime();
	}
}

void CTsugiBotManager::MonitorBotCVars()
{
	if (cv_bot_nav_edit.value != 0.0f)
	{
		EditNavAreas(m_editCmd);
		m_editCmd = EDIT_NONE;
	}

	if (m_isAnalysisRequested && !TheNavAreaList.empty())
	{
		AckAnalysisRequest();
		m_generator.StartAnalysis();
		return;
	}

	if (gpGlobals->time >= m_flNextCVarCheck)
	{
		if (cv_bot_show_danger.value != 0.0f)
			DrawDanger();

		MaintainBotQuota();
		UpdateGameKind();
		m_flNextCVarCheck = gpGlobals->time + 0.3f;
	}
}

// ---------------------------------------------------------------------------
// Adding and removing bots
// ---------------------------------------------------------------------------
CTsugiBot *CTsugiBotManager::AddBot(const BotProfile *profile)
{
	if (UTIL_ClientsInGame() >= gpGlobals->maxClients)
	{
		CONSOLE_ECHO("Unable to create bot: Server is full (%d/%d clients).\n", UTIL_ClientsInGame(), gpGlobals->maxClients);
		return nullptr;
	}

	// build a unique name
	char netname[64];
	if (cv_bot_prefix.string && cv_bot_prefix.string[0])
		Q_snprintf(netname, sizeof(netname), "%s %s", cv_bot_prefix.string, profile->GetName());
	else
		Q_strlcpy(netname, profile->GetName());

	if (UTIL_IsNameTaken(netname))
	{
		char base[56];
		Q_strlcpy(base, netname);

		for (int n = 2; n < 100 && UTIL_IsNameTaken(netname); n++)
			Q_snprintf(netname, sizeof(netname), "%s (%d)", base, n);
	}

	edict_t *pentBot = (*g_engfuncs.pfnCreateFakeClient)(netname);
	if (FNullEnt(pentBot))
	{
		CONSOLE_ECHO("Unable to create bot: pfnCreateFakeClient() returned null.\n");
		return nullptr;
	}

	// let the game DLL build its player object from scratch
	if (pentBot->pvPrivateData)
		FREE_PRIVATE(pentBot);

	pentBot->pvPrivateData = nullptr;
	pentBot->v.frags = 0;

	int index = ENTINDEX(pentBot);
	char *infobuffer = GET_INFOKEYBUFFER(pentBot);

	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"rate", (char *)"3500");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"cl_updaterate", (char *)"20");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"cl_lw", (char *)"1");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"cl_lc", (char *)"1");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"tracker", (char *)"0");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"cl_dlmax", (char *)"128");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"lefthand", (char *)"1");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"friends", (char *)"0");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"dm", (char *)"0");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"ah", (char *)"1");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"_vgui_menus", (char *)"0");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"*bot", (char *)"1");
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"*tsugibot", (char *)"1");

	// model and colors from the profile, random where it sets none
	PlayerAppearance_Apply(index, infobuffer, profile);

	// create the game DLL's player entity, then connect like a real client
	CALL_GAME_ENTITY(PLID, "player", VARS(pentBot));

	char reject[128] = {};
	if (!MDLL_ClientConnect(pentBot, netname, (char *)"127.0.0.1", reject))
	{
		CONSOLE_ECHO("Unable to create bot: the game refused the connection (%s).\n", reject);
		SERVER_COMMAND(SharedVarArgs("kick #%d\n", GETPLAYERUSERID(pentBot)));
		return nullptr;
	}

	MDLL_ClientPutInServer(pentBot);
	pentBot->v.flags |= FL_FAKECLIENT;

	CTsugiBot *pBot = new CTsugiBot;
	pBot->Initialize(profile, pentBot);

	delete m_bots[index];
	m_bots[index] = pBot;
	memset(&m_track[index], 0, sizeof(m_track[index]));

	if (IS_DEDICATED_SERVER())
		CONSOLE_ECHO("Added bot %s to server\n", netname);

	return pBot;
}

void CTsugiBotManager::KickBot(CTsugiBot *pBot)
{
	if (!pBot)
		return;

	SERVER_COMMAND(SharedVarArgs("kick #%d\n", GETPLAYERUSERID(pBot->edict())));
}

// Process the "tsugibot_add" console command
bool CTsugiBotManager::BotAddCommand(bool isFromConsole, const char *profileName)
{
	// dont allow bots to join if the Navigation Area is being generated
	if (IsLearningMap())
		return false;

	// a map without a nav mesh: build it first, like CS does
	if (TheNavAreaList.empty())
	{
		if (cv_bot_auto_generate.value > 0.0f)
		{
			if (!m_autoGenerateChecked)
			{
				m_autoGenerateChecked = true;
				GenerateNavigationMap();
			}
		}
		else if (isFromConsole)
		{
			CONSOLE_ECHO("[TSUGIBOT] This map has no navigation mesh. Run 'tsugibot_nav_generate' first.\n");
		}

		return false;
	}

	const BotProfile *profile = nullptr;
	if (profileName && profileName[0])
	{
		if (UTIL_IsNameTaken(profileName))
		{
			CONSOLE_ECHO("Error - %s is already in the game.\n", profileName);
			return true;
		}

		profile = TheBotProfiles->GetProfile(profileName);
		if (!profile)
		{
			CONSOLE_ECHO("Error - no profile for '%s' exists.\n", profileName);
			return true;
		}
	}
	else
	{
		profile = TheBotProfiles->GetRandomProfile(GetDifficultyLevel());

		// out of named profiles - use a generic one, numbered
		if (!profile)
			profile = TheBotProfiles->GetGenericProfile(GetDifficultyLevel());
	}

	// create the bot
	if (AddBot(profile))
	{
		if (isFromConsole)
		{
			// increase the bot quota to account for manually added bot
			int newQuota = (int)cv_bot_quota.value + 1;
			CVAR_SET_FLOAT("tsugibot_quota", Q_clamp(newQuota, 0, gpGlobals->maxClients));
		}
	}
	else if (!isFromConsole)
	{
		// decrease the bot quota
		int newQuota = (int)cv_bot_quota.value - 1;
		CVAR_SET_FLOAT("tsugibot_quota", Q_clamp(newQuota, 0, (int)cv_bot_quota.value));
	}

	return true;
}

void CTsugiBotManager::MaintainBotQuota()
{
	if (IsLearningMap())
		return;

	int totalHumansInGame = UTIL_HumansInGame();
	int humanPlayersInGame = UTIL_HumansInGame(true);

	// don't add bots until local player has been registered, to make sure he's player ID #1
	if (!IS_DEDICATED_SERVER() && totalHumansInGame == 0)
		return;

	int desiredBotCount = int(cv_bot_quota.value);
	int occupiedBotSlots = 0;
	for (int i = 1; i <= 32; i++)
	{
		if (m_bots[i])
			occupiedBotSlots++;
	}

	if (!Q_stricmp(cv_bot_quota_mode.string, "fill"))
	{
		// we want the number of bots and humans together to equal tsugibot_quota
		desiredBotCount = Q_max(0, desiredBotCount - humanPlayersInGame);
	}
	else if (!Q_stricmp(cv_bot_quota_mode.string, "match"))
	{
		// we want the number of bots to be tsugibot_quota * total humans
		desiredBotCount = Q_max<int>(0, int(cv_bot_quota.value * humanPlayersInGame));
	}

	// wait for a player to join, if necessary
	if (cv_bot_join_after_player.value > 0.0f && humanPlayersInGame == 0)
		desiredBotCount = 0;

	// wait until the map has been loaded for a bit
	if (cv_bot_join_delay.value > gpGlobals->time - m_serverActiveTimestamp)
		desiredBotCount = 0;

	// if bots will auto-vacate, we need to keep one slot open to allow players to join
	if (cv_bot_auto_vacate.value > 0.0f)
		desiredBotCount = Q_min(desiredBotCount, gpGlobals->maxClients - (totalHumansInGame + 1));
	else
		desiredBotCount = Q_min(desiredBotCount, gpGlobals->maxClients - totalHumansInGame);

	// add bots if necessary
	if (desiredBotCount > occupiedBotSlots)
	{
		BotAddCommand();
	}
	else if (desiredBotCount < occupiedBotSlots)
	{
		// kick a bot to maintain quota: the most recently added one
		CTsugiBot *pKick = nullptr;
		for (int i = 1; i <= 32; i++)
		{
			if (m_bots[i] && (!pKick || m_bots[i]->GetID() > pKick->GetID()))
				pKick = m_bots[i];
		}

		if (pKick)
		{
			CONSOLE_ECHO("Kicking %s to maintain quota.\n", pKick->GetPlayerName());
			KickBot(pKick);
		}
	}
}

// ---------------------------------------------------------------------------
// Server commands
// ---------------------------------------------------------------------------
static void TsugiBot_ServerCommandHandler()
{
	if (TheTsugiBots())
		TheTsugiBots()->ServerCommand(CMD_ARGV(0));
}

static const char *s_serverCommands[] =
{
	"tsugibot_about", "tsugibot_add", "tsugibot_kick", "tsugibot_kill", "tsugibot_goto_mark", "tsugibot_memory_usage",
	"tsugibot_nav_generate", "tsugibot_nav_analyze", "tsugibot_nav_save", "tsugibot_nav_load", "tsugibot_nav_strip",
	"tsugibot_nav_delete", "tsugibot_nav_split", "tsugibot_nav_merge", "tsugibot_nav_mark", "tsugibot_nav_begin_area",
	"tsugibot_nav_end_area", "tsugibot_nav_connect", "tsugibot_nav_disconnect", "tsugibot_nav_splice",
	"tsugibot_nav_crouch", "tsugibot_nav_jump", "tsugibot_nav_precise", "tsugibot_nav_no_jump",
	"tsugibot_nav_use_place", "tsugibot_nav_toggle_place_mode", "tsugibot_nav_place_floodfill",
	"tsugibot_nav_place_pick", "tsugibot_nav_toggle_place_painting", "tsugibot_nav_mark_unnamed",
	"tsugibot_nav_warp", "tsugibot_nav_corner_select", "tsugibot_nav_corner_raise", "tsugibot_nav_corner_lower",
	"tsugibot_nav_check_consistency",
};

void CTsugiBotManager::RegisterServerCommands()
{
	for (unsigned int i = 0; i < ARRAYSIZE(s_serverCommands); i++)
		REG_SVR_COMMAND((char *)s_serverCommands[i], TsugiBot_ServerCommandHandler);
}

void CTsugiBotManager::ServerCommand(const char *pcmd)
{
	if (!m_bServerActive)
	{
		CONSOLE_ECHO("[TSUGIBOT] No map is running.\n");
		return;
	}

	const char *msg = CMD_ARGV(1);

	if (FStrEq(pcmd, "tsugibot_about"))
	{
		char buffer[600];
		Q_snprintf(buffer, sizeof(buffer),
			"\n--------------------------------------------------------------------------\n"
			"TsugiBot %s - Metamod-P bot plugin\n"
			"AI ported from the ReGameDLL_CS bot (originally by Michael S. Booth,\n"
			"Turtle Rock Studios)\n\n"
			"Loaded as: %s\n"
			"Monster relationships: %s\n"
			"--------------------------------------------------------------------------\n\n",
			TSUGIBOT_VERSION, Plugin_LoadModeName(), Monsters_RelationshipSource());

		CONSOLE_ECHO(buffer);
	}
	else if (FStrEq(pcmd, "tsugibot_add"))
	{
		BotAddCommand(FROM_CONSOLE, CMD_ARGC() >= 2 ? msg : nullptr);
	}
	else if (FStrEq(pcmd, "tsugibot_kill"))
	{
		bool killThemAll = (CMD_ARGC() == 1 || FStrEq(msg, "all"));

		for (int i = 1; i <= 32; i++)
		{
			CTsugiBot *pBot = m_bots[i];
			if (!pBot || !pBot->IsAlive())
				continue;

			if (killThemAll || !Q_stricmp(pBot->GetPlayerName(), msg))
				MDLL_ClientKill(pBot->edict());
		}
	}
	else if (FStrEq(pcmd, "tsugibot_kick"))
	{
		bool kickThemAll = (CMD_ARGC() == 1 || FStrEq(msg, "all"));
		bool fillMode = !Q_stricmp(cv_bot_quota_mode.string, "fill");

		for (int i = 1; i <= 32; i++)
		{
			CTsugiBot *pBot = m_bots[i];
			if (!pBot)
				continue;

			if (kickThemAll || !Q_stricmp(pBot->GetPlayerName(), msg))
			{
				// adjust bot quota so kicked bot is not immediately added back in
				int newQuota = (int)cv_bot_quota.value - 1;
				KickBot(pBot);

				if (kickThemAll || !fillMode)
					CVAR_SET_FLOAT("tsugibot_quota", Q_clamp(newQuota, 0, (int)cv_bot_quota.value));
			}
		}

		if (kickThemAll || cv_bot_quota.value < 0.0f)
			CVAR_SET_FLOAT("tsugibot_quota", 0);
	}
	else if (FStrEq(pcmd, "tsugibot_nav_generate"))
	{
		GenerateNavigationMap();
	}
	else if (FStrEq(pcmd, "tsugibot_nav_delete"))			m_editCmd = EDIT_DELETE;
	else if (FStrEq(pcmd, "tsugibot_nav_split"))			m_editCmd = EDIT_SPLIT;
	else if (FStrEq(pcmd, "tsugibot_nav_merge"))			m_editCmd = EDIT_MERGE;
	else if (FStrEq(pcmd, "tsugibot_nav_mark"))				m_editCmd = EDIT_MARK;
	else if (FStrEq(pcmd, "tsugibot_nav_begin_area"))		m_editCmd = EDIT_BEGIN_AREA;
	else if (FStrEq(pcmd, "tsugibot_nav_end_area"))			m_editCmd = EDIT_END_AREA;
	else if (FStrEq(pcmd, "tsugibot_nav_connect"))			m_editCmd = EDIT_CONNECT;
	else if (FStrEq(pcmd, "tsugibot_nav_disconnect"))		m_editCmd = EDIT_DISCONNECT;
	else if (FStrEq(pcmd, "tsugibot_nav_splice"))			m_editCmd = EDIT_SPLICE;
	else if (FStrEq(pcmd, "tsugibot_nav_crouch"))			m_editCmd = EDIT_ATTRIB_CROUCH;
	else if (FStrEq(pcmd, "tsugibot_nav_jump"))				m_editCmd = EDIT_ATTRIB_JUMP;
	else if (FStrEq(pcmd, "tsugibot_nav_precise"))			m_editCmd = EDIT_ATTRIB_PRECISE;
	else if (FStrEq(pcmd, "tsugibot_nav_no_jump"))			m_editCmd = EDIT_ATTRIB_NO_JUMP;
	else if (FStrEq(pcmd, "tsugibot_nav_toggle_place_mode"))		m_editCmd = EDIT_TOGGLE_PLACE_MODE;
	else if (FStrEq(pcmd, "tsugibot_nav_place_floodfill"))			m_editCmd = EDIT_PLACE_FLOODFILL;
	else if (FStrEq(pcmd, "tsugibot_nav_place_pick"))				m_editCmd = EDIT_PLACE_PICK;
	else if (FStrEq(pcmd, "tsugibot_nav_toggle_place_painting"))	m_editCmd = EDIT_TOGGLE_PLACE_PAINTING;
	else if (FStrEq(pcmd, "tsugibot_nav_mark_unnamed"))		m_editCmd = EDIT_MARK_UNNAMED;
	else if (FStrEq(pcmd, "tsugibot_nav_warp"))				m_editCmd = EDIT_WARP_TO_MARK;
	else if (FStrEq(pcmd, "tsugibot_nav_corner_select"))	m_editCmd = EDIT_SELECT_CORNER;
	else if (FStrEq(pcmd, "tsugibot_nav_corner_raise"))		m_editCmd = EDIT_RAISE_CORNER;
	else if (FStrEq(pcmd, "tsugibot_nav_corner_lower"))		m_editCmd = EDIT_LOWER_CORNER;
	else if (FStrEq(pcmd, "tsugibot_nav_analyze"))
	{
		m_isAnalysisRequested = true;
	}
	else if (FStrEq(pcmd, "tsugibot_nav_strip"))
	{
		StripNavigationAreas();
	}
	else if (FStrEq(pcmd, "tsugibot_nav_save"))
	{
		char filename[256];
		Q_strlcpy(filename, GetNavMapFilename());

		if (SaveNavigationMap(filename))
			CONSOLE_ECHO("Navigation map '%s' saved.\n", filename);
		else
			CONSOLE_ECHO("ERROR: Cannot save navigation map '%s'.\n", filename);
	}
	else if (FStrEq(pcmd, "tsugibot_nav_load"))
	{
		m_isMapDataLoaded = false; // force nav reload
		LoadNavigationMap();
	}
	else if (FStrEq(pcmd, "tsugibot_nav_use_place"))
	{
		if (CMD_ARGC() == 1)
		{
			// no arguments = list all available places
			int i = 0;
			for (Place place = 1; TheNavAreaGrid.IDToName(place); place++)
			{
				const char *name = TheNavAreaGrid.IDToName(place);

				if (place == GetNavPlace())
					CONSOLE_ECHO("--> %-26s", name);
				else
					CONSOLE_ECHO("%-30s", name);

				if (!(++i % 3))
					CONSOLE_ECHO("\n");
			}

			CONSOLE_ECHO("\n");
		}
		else
		{
			Place place = TheNavAreaGrid.NameToID(msg);
			if (place != UNDEFINED_PLACE)
			{
				CONSOLE_ECHO("Current place set to '%s'\n", TheNavAreaGrid.IDToName(place));
				SetNavPlace(place);
			}
			else
			{
				CONSOLE_ECHO("Error - unknown place name '%s'\n", msg);
			}
		}
	}
	else if (FStrEq(pcmd, "tsugibot_goto_mark"))
	{
		// tell the first bot we find to go to our marked area
		CNavArea *area = GetMarkedArea();
		if (area)
		{
			for (int i = 1; i <= 32; i++)
			{
				if (m_bots[i] && m_bots[i]->IsAlive())
				{
					m_bots[i]->MoveTo(area->GetCenter(), FASTEST_ROUTE);
					break;
				}
			}
		}
	}
	else if (FStrEq(pcmd, "tsugibot_memory_usage"))
	{
		CONSOLE_ECHO("Memory usage:\n");
		CONSOLE_ECHO("  %d bytes per bot\n", (int)sizeof(CTsugiBot));
		CONSOLE_ECHO("  %d Navigation Areas @ %d bytes each = %d bytes\n",
			TheNavAreaGrid.GetNavAreaCount(),
			(int)sizeof(CNavArea),
			TheNavAreaGrid.GetNavAreaCount() * (int)sizeof(CNavArea));
		CONSOLE_ECHO("  %d Hiding Spots @ %d bytes each = %d bytes\n",
			(int)TheHidingSpotList.size(),
			(int)sizeof(HidingSpot),
			(int)(sizeof(HidingSpot) * TheHidingSpotList.size()));
	}
	else if (FStrEq(pcmd, "tsugibot_nav_check_consistency"))
	{
		if (CMD_ARGC() != 2)
		{
			CONSOLE_ECHO("usage: tsugibot_nav_check_consistency <mapname>\n");
			return;
		}

		SanityCheckNavigationMap(msg);
	}
}
