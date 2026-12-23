// bot_weapons.cpp - weapon knowledge and user message tracking.

#include "tsugibot_common.h"
#include "bot/bot_util.h"
#include "bot/bot_weapons.h"
#include "bot/player_teams.h"

BotWeaponDatabase TheBotWeapons;

// Implemented by the bot manager
void TsugiBots_OnDeathMsg(int killerIndex, int victimIndex);

// ---------------------------------------------------------------------------
// Known weapons (Half-Life, Opposing Force). Everything else is classified
// from its HUD slot.
// ---------------------------------------------------------------------------
struct KnownWeapon
{
	const char *name;
	WeaponClassType weaponClass;
	int priority;
	float minRange;
	float idealRange;
	float maxRange;
	bool isAutomatic;
	bool firesUnderwater;
	BotWeaponCharge charge;	// leave out for weapons without a charged fire
	BotWeaponAltFire altFire;	// leave out for weapons whose other mode the bots don't use
	int ammoPerShot;		// leave out for 1
};

// Half-Life gauss (dlls/gauss.cpp): secondary fire charges. A full charge takes
// 1.5s in multiplayer and 4s in single player, and 10s after the charge started
// the gun zaps its owner for 50 damage. Charging eats one uranium to start and
// one per 0.1s (multiplayer) until full, about 16 in all. A charged shot knocks
// the shooter back and can punch through a wall, losing one damage point per
// unit of wall (200 at full charge). The primary fire takes 2 uranium a shot
// and only clicks with 1 left.
static const BotWeaponCharge s_gaussCharge = { IN_ATTACK2, 1.5f, 4.0f, 8.5f, 16, 200.0f, 64.0f };

// Half-Life glock (dlls/glock.cpp): secondary fire shoots faster (0.2s instead
// of 0.3s) with ten times the spread. Worth it only up close.
static const BotWeaponAltFire s_glockAltFire = { IN_ATTACK2, 0.0f, 350.0f, 0, false, 0.0f, 0.0f };

// Half-Life MP5 (dlls/mp5.cpp): secondary fire launches an AR grenade at 800
// units/s with half gravity. It explodes on contact for 100 damage in a 250
// unit radius, so never closer than that.
static const BotWeaponAltFire s_mp5AltFire = { IN_ATTACK2, 300.0f, 1200.0f, 0, true, 800.0f, 0.5f };

// Half-Life shotgun (dlls/shotgun.cpp): secondary fire is both barrels, 12
// pellets for 2 shells, then 1.5s to recover. A point blank finisher.
static const BotWeaponAltFire s_shotgunAltFire = { IN_ATTACK2, 0.0f, 160.0f, 2, false, 0.0f, 0.0f };

// Priorities are tuned against the range bonus in RateWeapon() (up to +20 at
// the ideal range, score / 4 past the max range):
//  - gauss outranks egon at every distance
//  - 9mmAR is short/medium range since its HL25 nerf; past about
//    550 units the 357 takes over
//  - the 357 only beats the crossbow up close (about 150-700 units); the
//    crossbow keeps the higher base priority and wins at long range
static const KnownWeapon s_knownWeapons[] =
{
	// Half-Life
	{ "weapon_crowbar",       WEAPONCLASS_MELEE,      10,   0.0f,   40.0f,   64.0f, true,  true  },
	{ "weapon_9mmhandgun",    WEAPONCLASS_PISTOL,     40,   0.0f,  400.0f, 2000.0f, false, false, {}, s_glockAltFire },
	{ "weapon_glock",         WEAPONCLASS_PISTOL,     40,   0.0f,  400.0f, 2000.0f, false, false, {}, s_glockAltFire },
	{ "weapon_357",           WEAPONCLASS_PISTOL,     62,   0.0f,  600.0f, 3000.0f, false, false },
	{ "weapon_python",        WEAPONCLASS_PISTOL,     62,   0.0f,  600.0f, 3000.0f, false, false },
	{ "weapon_9mmAR",         WEAPONCLASS_AUTOMATIC,  70,   0.0f,  300.0f,  800.0f, true,  false, {}, s_mp5AltFire },
	{ "weapon_mp5",           WEAPONCLASS_AUTOMATIC,  70,   0.0f,  300.0f,  800.0f, true,  false, {}, s_mp5AltFire },
	{ "weapon_shotgun",       WEAPONCLASS_SHOTGUN,    75,   0.0f,  200.0f,  800.0f, true,  false, {}, s_shotgunAltFire },
	{ "weapon_crossbow",      WEAPONCLASS_SNIPER,     64,   0.0f, 1000.0f, 4000.0f, false, true  },
	{ "weapon_rpg",           WEAPONCLASS_EXPLOSIVE,  65, 300.0f,  800.0f, 3000.0f, false, false },
	{ "weapon_gauss",         WEAPONCLASS_AUTOMATIC,  90,   0.0f,  600.0f, 3000.0f, true,  false, s_gaussCharge, {}, 2 },
	{ "weapon_egon",          WEAPONCLASS_AUTOMATIC,  78,   0.0f,  300.0f, 1000.0f, true,  false },
	{ "weapon_hornetgun",     WEAPONCLASS_AUTOMATIC,  50,   0.0f,  400.0f, 1500.0f, true,  true  },
	{ "weapon_handgrenade",   WEAPONCLASS_GRENADE,     5, 300.0f,  500.0f,  900.0f, false, true  },
	{ "weapon_satchel",       WEAPONCLASS_TRAP,        0,   0.0f,    0.0f,    0.0f, false, true  },
	{ "weapon_tripmine",      WEAPONCLASS_TRAP,        0,   0.0f,    0.0f,    0.0f, false, true  },
	{ "weapon_snark",         WEAPONCLASS_TRAP,        0,   0.0f,    0.0f,    0.0f, false, true  },

	// Opposing Force
	{ "weapon_pipewrench",    WEAPONCLASS_MELEE,      12,   0.0f,   40.0f,   64.0f, true,  true  },
	{ "weapon_knife",         WEAPONCLASS_MELEE,      11,   0.0f,   40.0f,   64.0f, true,  true  },
	{ "weapon_grapple",       WEAPONCLASS_TOOL,        0,   0.0f,    0.0f,    0.0f, false, true  },
	{ "weapon_eagle",         WEAPONCLASS_PISTOL,     55,   0.0f,  600.0f, 3000.0f, false, false },
	{ "weapon_m249",          WEAPONCLASS_AUTOMATIC,  78,   0.0f,  600.0f, 2500.0f, true,  false },
	{ "weapon_sniperrifle",   WEAPONCLASS_SNIPER,     64,   0.0f, 1200.0f, 8000.0f, false, false },
	{ "weapon_displacer",     WEAPONCLASS_EXPLOSIVE,  60, 300.0f,  800.0f, 2500.0f, false, false },
	{ "weapon_sporelauncher", WEAPONCLASS_EXPLOSIVE,  58, 250.0f,  700.0f, 2000.0f, false, true  },
	{ "weapon_shockrifle",    WEAPONCLASS_AUTOMATIC,  72,   0.0f,  500.0f, 2000.0f, true,  false },
	{ "weapon_penguin",       WEAPONCLASS_TRAP,        0,   0.0f,    0.0f,    0.0f, false, true  },
};

float BotWeaponCharge::GetFullChargeTime() const
{
	// HL game rules are multiplayer whenever deathmatch is set
	if (gpGlobals->deathmatch == 0.0f && fullChargeTimeSP > 0.0f)
		return fullChargeTimeSP;

	return fullChargeTime;
}

void BotWeaponState::Reset()
{
	activeId = 0;
	clip = -1;
	lastClipChange = 0.0f;
	for (int i = 0; i < MAX_BOT_AMMO_SLOTS; i++)
		ammo[i] = 0;
}

BotWeaponDatabase::BotWeaponDatabase()
{
	memset(m_info, 0, sizeof(m_info));
	for (int i = 0; i < 33; i++)
		m_state[i].Reset();
}

void BotWeaponDatabase::Reset()
{
	for (int i = 0; i < 33; i++)
		m_state[i].Reset();
}

const BotWeaponInfo *BotWeaponDatabase::GetInfo(int id) const
{
	if (id <= 0 || id >= MAX_BOT_WEAPONS || !m_info[id].valid)
		return nullptr;

	return &m_info[id];
}

const BotWeaponInfo *BotWeaponDatabase::GetInfo(const char *name) const
{
	for (int i = 1; i < MAX_BOT_WEAPONS; i++)
	{
		if (m_info[i].valid && !Q_stricmp(m_info[i].name, name))
			return &m_info[i];
	}

	return nullptr;
}

BotWeaponState *BotWeaponDatabase::GetState(int playerIndex)
{
	if (playerIndex < 1 || playerIndex > 32)
		return nullptr;

	return &m_state[playerIndex];
}

void BotWeaponDatabase::Classify(BotWeaponInfo *info)
{
	for (unsigned int i = 0; i < ARRAYSIZE(s_knownWeapons); i++)
	{
		const KnownWeapon &known = s_knownWeapons[i];
		if (Q_stricmp(known.name, info->name))
			continue;

		info->weaponClass = known.weaponClass;
		info->priority = known.priority;
		info->minRange = known.minRange;
		info->idealRange = known.idealRange;
		info->maxRange = known.maxRange;
		info->isAutomatic = known.isAutomatic;
		info->firesUnderwater = known.firesUnderwater;
		info->charge = known.charge;
		info->altFire = known.altFire;
		info->ammoPerShot = known.ammoPerShot > 0 ? known.ammoPerShot : 1;
		return;
	}

	// Unknown weapon: guess from the HUD layout every HL mod inherits
	// (bucket 1 melee, 2 handguns, 3 long guns, 4 heavy, 5 grenades/items).
	info->ammoPerShot = 1;
	info->isAutomatic = true;
	info->firesUnderwater = false;
	info->minRange = 0.0f;

	switch (info->slot)
	{
	case 0:
		if (info->ammo1 < 0)
		{
			info->weaponClass = WEAPONCLASS_MELEE;
			info->priority = 10;
			info->idealRange = 40.0f;
			info->maxRange = 64.0f;
			info->firesUnderwater = true;
		}
		else
		{
			info->weaponClass = WEAPONCLASS_PISTOL;
			info->priority = 35;
			info->idealRange = 400.0f;
			info->maxRange = 2000.0f;
		}
		break;

	case 1:
		info->weaponClass = WEAPONCLASS_PISTOL;
		info->priority = 45;
		info->idealRange = 400.0f;
		info->maxRange = 2000.0f;
		info->isAutomatic = false;
		break;

	case 2:
		info->weaponClass = WEAPONCLASS_AUTOMATIC;
		info->priority = 70;
		info->idealRange = 500.0f;
		info->maxRange = 2500.0f;
		break;

	case 3:
		info->weaponClass = WEAPONCLASS_AUTOMATIC;
		info->priority = 65;
		info->minRange = 150.0f;
		info->idealRange = 700.0f;
		info->maxRange = 3000.0f;
		break;

	default:
		info->weaponClass = WEAPONCLASS_TRAP;
		info->priority = 0;
		info->idealRange = 0.0f;
		info->maxRange = 0.0f;
		info->isAutomatic = false;
		break;
	}
}

void BotWeaponDatabase::OnWeaponList(const char *name, int ammo1, int max1, int ammo2, int max2, int slot, int position, int id, int flags)
{
	if (id <= 0 || id >= MAX_BOT_WEAPONS)
		return;

	BotWeaponInfo *info = &m_info[id];
	if (info->valid && !Q_strcmp(info->name, name))
		return;

	memset(info, 0, sizeof(*info));
	info->valid = true;
	Q_strlcpy(info->name, name, sizeof(info->name));
	info->id = id;
	info->ammo1 = ammo1;
	info->maxAmmo1 = max1;
	info->ammo2 = ammo2;
	info->maxAmmo2 = max2;
	info->slot = slot;
	info->position = position;
	info->flags = flags;

	Classify(info);
}

void BotWeaponDatabase::OnCurWeapon(int playerIndex, int state, int id, int clip)
{
	BotWeaponState *ws = GetState(playerIndex);
	if (!ws)
		return;

	// state 0 = weapon not active (holstered, or the "lost all weapons" message)
	if (state == 0)
	{
		if (id == 0 || id == ws->activeId)
		{
			if (id == 0)
				ws->activeId = 0;
		}
		return;
	}

	if (ws->activeId != id || ws->clip != clip)
		ws->lastClipChange = gpGlobals->time;

	ws->activeId = id;

	// HL sends 255 (-1 as byte) for weapons without a clip
	ws->clip = (clip == 255 || clip < 0) ? -1 : clip;
}

void BotWeaponDatabase::OnAmmoX(int playerIndex, int ammoIndex, int amount)
{
	BotWeaponState *ws = GetState(playerIndex);
	if (!ws || ammoIndex < 0 || ammoIndex >= MAX_BOT_AMMO_SLOTS)
		return;

	ws->ammo[ammoIndex] = amount;
}

bool BotWeaponDatabase::HasWeapon(const edict_t *pPlayer, int id)
{
	if (id <= 0 || id >= 32)
		return false;

	return (pPlayer->v.weapons & (1 << id)) != 0;
}

int BotWeaponDatabase::GetTotalAmmo(int playerIndex, const BotWeaponInfo *info) const
{
	if (!info)
		return 0;

	if (info->ammo1 < 0)
		return -1;	// melee and the like never run dry

	const BotWeaponState *ws = &m_state[Q_clamp(playerIndex, 0, 32)];

	int total = 0;
	if (info->ammo1 < MAX_BOT_AMMO_SLOTS)
		total += ws->ammo[info->ammo1];

	if (ws->activeId == info->id && ws->clip > 0)
		total += ws->clip;

	return total;
}

// ---------------------------------------------------------------------------
// User message tracking
// ---------------------------------------------------------------------------
enum TrackedMessage
{
	MSG_TRACK_NONE = 0,
	MSG_TRACK_WEAPONLIST,
	MSG_TRACK_CURWEAPON,
	MSG_TRACK_AMMOX,
	MSG_TRACK_DEATHMSG,
	MSG_TRACK_TEAMINFO,

	NUM_TRACKED_MESSAGES
};

static const char *s_trackedNames[NUM_TRACKED_MESSAGES] = { "", "WeaponList", "CurWeapon", "AmmoX", "DeathMsg", "TeamInfo" };
static int s_trackedIds[NUM_TRACKED_MESSAGES] = { -1, -1, -1, -1, -1, -1 };

static TrackedMessage s_curMessage = MSG_TRACK_NONE;
static int s_curPlayerIndex = 0;
static int s_argCount = 0;
static int s_intArgs[16];
static char s_strArg[64];

void BotMessages_OnRegUserMsg(const char *name, int msgId)
{
	if (!name)
		return;

	for (int i = 1; i < NUM_TRACKED_MESSAGES; i++)
	{
		if (!Q_strcmp(name, s_trackedNames[i]))
			s_trackedIds[i] = msgId;
	}
}

void BotMessages_LookupIds()
{
	// Metamod remembers the messages the game DLL registered, which covers
	// the case where the plugin was loaded after the game DLL.
	for (int i = 1; i < NUM_TRACKED_MESSAGES; i++)
	{
		if (s_trackedIds[i] > 0)
			continue;

		int size = 0;
		int id = GET_USER_MSG_ID(&Plugin_info, s_trackedNames[i], &size);
		if (id > 0)
			s_trackedIds[i] = id;
	}
}

void BotMessages_Begin(int msg_dest, int msg_type, const float *pOrigin, edict_t *ed)
{
	s_curMessage = MSG_TRACK_NONE;
	s_argCount = 0;
	s_strArg[0] = '\0';

	for (int i = 1; i < NUM_TRACKED_MESSAGES; i++)
	{
		if (s_trackedIds[i] > 0 && s_trackedIds[i] == msg_type)
		{
			s_curMessage = (TrackedMessage)i;
			break;
		}
	}

	if (s_curMessage == MSG_TRACK_NONE)
		return;

	s_curPlayerIndex = ed ? ENTINDEX(ed) : 0;

	// per-player messages are only interesting when we know who they are for
	if ((s_curMessage == MSG_TRACK_CURWEAPON || s_curMessage == MSG_TRACK_AMMOX) &&
		(s_curPlayerIndex < 1 || s_curPlayerIndex > gpGlobals->maxClients))
	{
		s_curMessage = MSG_TRACK_NONE;
	}
}

void BotMessages_WriteInt(int value)
{
	if (s_curMessage == MSG_TRACK_NONE)
		return;

	if (s_argCount < (int)ARRAYSIZE(s_intArgs))
		s_intArgs[s_argCount] = value;

	s_argCount++;
}

void BotMessages_WriteFloat(float value)
{
	BotMessages_WriteInt((int)value);
}

void BotMessages_WriteString(const char *value)
{
	if (s_curMessage == MSG_TRACK_NONE)
		return;

	// the tracked messages carry a single string at most; remember the first one
	if (!s_strArg[0] && value)
		Q_strlcpy(s_strArg, value, sizeof(s_strArg));

	// keep argument positions consistent
	if (s_argCount < (int)ARRAYSIZE(s_intArgs))
		s_intArgs[s_argCount] = 0;

	s_argCount++;
}

void BotMessages_End()
{
	switch (s_curMessage)
	{
	case MSG_TRACK_WEAPONLIST:
		// string name, byte ammo1, byte max1, byte ammo2, byte max2, byte slot, byte pos, byte id, byte flags
		if (s_argCount >= 9)
		{
			int ammo1 = (signed char)s_intArgs[1];
			int ammo2 = (signed char)s_intArgs[3];
			TheBotWeapons.OnWeaponList(s_strArg, ammo1, s_intArgs[2] & 0xFF, ammo2, s_intArgs[4] & 0xFF,
				s_intArgs[5], s_intArgs[6], s_intArgs[7], s_intArgs[8]);
		}
		break;

	case MSG_TRACK_CURWEAPON:
		// byte state, byte id, byte clip
		if (s_argCount >= 3)
			TheBotWeapons.OnCurWeapon(s_curPlayerIndex, s_intArgs[0], s_intArgs[1] & 0xFF, s_intArgs[2] & 0xFF);
		break;

	case MSG_TRACK_AMMOX:
		// byte ammo index, byte amount
		if (s_argCount >= 2)
			TheBotWeapons.OnAmmoX(s_curPlayerIndex, s_intArgs[0], s_intArgs[1] & 0xFF);
		break;

	case MSG_TRACK_DEATHMSG:
		// byte killer, byte victim, (byte headshot in CS), string weapon
		if (s_argCount >= 2)
			TsugiBots_OnDeathMsg(s_intArgs[0], s_intArgs[1]);
		break;

	case MSG_TRACK_TEAMINFO:
		// byte player, string team name
		if (s_argCount >= 2)
			PlayerTeams_OnTeamInfo(s_intArgs[0], s_strArg, s_curPlayerIndex == 0);
		break;

	default:
		break;
	}

	s_curMessage = MSG_TRACK_NONE;
}
