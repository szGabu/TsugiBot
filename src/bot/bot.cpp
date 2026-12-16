// bot.cpp - CBot, the body of a bot.
// Ported from ReGameDLL_CS game_shared/bot/bot.cpp.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/bot.h"
#include "bot/bot_profile.h"

unsigned int CBot::m_nextID = 1;

CBot::CBot()
{
	pev = nullptr;
	m_pEdict = nullptr;
	m_index = 0;
	m_profile = nullptr;

	// the profile will be attached after this instance is constructed
	m_id = m_nextID++;

	m_flNextBotThink = 0.0f;
	m_flNextFullBotThink = 0.0f;
	m_flPreviousCommandTime = 0.0f;
	m_isRunning = true;
	m_isCrouching = false;
	m_forwardSpeed = 0.0f;
	m_strafeSpeed = 0.0f;
	m_verticalSpeed = 0.0f;
	m_buttonFlags = 0;
	m_jumpTimestamp = 0.0f;
	m_postureStackIndex = 0;
	m_reloadTimestamp = 0.0f;
}

// Prepare bot for action
bool CBot::Initialize(const BotProfile *profile, edict_t *pEdict)
{
	m_profile = profile;
	m_pEdict = pEdict;
	m_index = ENTINDEX(pEdict);
	pev = &pEdict->v;

	m_flPreviousCommandTime = gpGlobals->time;
	return true;
}

void CBot::Spawn()
{
	// Make sure everyone knows we are a bot
	pev->flags |= (FL_CLIENT | FL_FAKECLIENT);

	m_flNextBotThink = gpGlobals->time + g_flBotCommandInterval;
	m_flNextFullBotThink = gpGlobals->time + g_flBotFullThinkInterval;
	m_flPreviousCommandTime = gpGlobals->time;

	m_isRunning = true;
	m_isCrouching = false;
	m_postureStackIndex = 0;

	m_jumpTimestamp = 0.0f;
	m_reloadTimestamp = 0.0f;

	// Command interface variable initialization
	ResetCommand();

	// Allow derived classes to setup at spawn time
	SpawnBot();
}

// Invoked by the bot manager every server frame.
// The AI runs at the original rates (upkeep 30Hz, full update 10Hz), but a
// movement command is sent every frame: a fake client only moves when the
// plugin runs its usercmd.
void CBot::BotThink()
{
	if (gpGlobals->time >= m_flNextBotThink)
	{
		m_flNextBotThink = gpGlobals->time + g_flBotCommandInterval;

		Upkeep();

		if (gpGlobals->time >= m_flNextFullBotThink)
		{
			m_flNextFullBotThink = gpGlobals->time + g_flBotFullThinkInterval;

			ResetCommand();
			Update();
		}
	}

	ExecuteCommand();
}

void CBot::MoveForward()
{
	m_forwardSpeed = GetMoveSpeed();
	m_buttonFlags |= IN_FORWARD;

	// make mutually exclusive
	m_buttonFlags &= ~IN_BACK;
}

void CBot::MoveBackward()
{
	m_forwardSpeed = -GetMoveSpeed();
	m_buttonFlags |= IN_BACK;

	// make mutually exclusive
	m_buttonFlags &= ~IN_FORWARD;
}

void CBot::StrafeLeft()
{
	m_strafeSpeed = -GetMoveSpeed();
	m_buttonFlags |= IN_MOVELEFT;

	// make mutually exclusive
	m_buttonFlags &= ~IN_MOVERIGHT;
}

void CBot::StrafeRight()
{
	m_strafeSpeed = GetMoveSpeed();
	m_buttonFlags |= IN_MOVERIGHT;

	// make mutually exclusive
	m_buttonFlags &= ~IN_MOVELEFT;
}

bool CBot::Jump(bool mustJump)
{
	if (IsJumping() || IsCrouching())
		return false;

	if (!mustJump)
	{
		const float minJumpInterval = 0.9f; // 1.5f;
		if (gpGlobals->time - m_jumpTimestamp < minJumpInterval)
			return false;
	}

	// still need sanity check for jumping frequency
	const float sanityInterval = 0.3f;
	if (gpGlobals->time - m_jumpTimestamp < sanityInterval)
		return false;

	// jump
	m_buttonFlags |= IN_JUMP;
	m_jumpTimestamp = gpGlobals->time;
	return true;
}

// Zero any MoveForward(), Jump(), etc
void CBot::ClearMovement()
{
	ResetCommand();
}

// Returns true if we are in the midst of a jump
bool CBot::IsJumping()
{
	// if long time after last jump, we can't be jumping
	if (gpGlobals->time - m_jumpTimestamp > 3.0f)
		return false;

	// if we just jumped, we're still jumping
	if (gpGlobals->time - m_jumpTimestamp < 1.0f)
		return true;

	// a little after our jump, we're jumping until we hit the ground
	if (pev->flags & FL_ONGROUND)
		return false;

	return true;
}

void CBot::Crouch()
{
	m_isCrouching = true;
}

void CBot::StandUp()
{
	m_isCrouching = false;
}

void CBot::UseEnvironment()
{
	m_buttonFlags |= IN_USE;
}

void CBot::PrimaryAttack()
{
	m_buttonFlags |= IN_ATTACK;
}

void CBot::ClearPrimaryAttack()
{
	m_buttonFlags &= ~IN_ATTACK;
}

void CBot::TogglePrimaryAttack()
{
	m_buttonFlags ^= IN_ATTACK;
}

void CBot::SecondaryAttack()
{
	m_buttonFlags |= IN_ATTACK2;
}

void CBot::Reload()
{
	m_buttonFlags |= IN_RELOAD;
	m_reloadTimestamp = gpGlobals->time;
}

const BotWeaponState *CBot::GetWeaponState() const
{
	return TheBotWeapons.GetState(m_index);
}

const BotWeaponInfo *CBot::GetActiveWeapon() const
{
	const BotWeaponState *ws = GetWeaponState();
	if (!ws)
		return nullptr;

	return TheBotWeapons.GetInfo(ws->activeId);
}

// Returns ratio of ammo left to max ammo (1 = full clip, 0 = empty)
float CBot::GetActiveWeaponAmmoRatio() const
{
	const BotWeaponInfo *info = GetActiveWeapon();
	const BotWeaponState *ws = GetWeaponState();
	if (!info || !ws)
		return 0.0f;

	// Weapons with no clip are always full
	if (ws->clip < 0)
		return 1.0f;

	// the max clip size isn't sent to clients: track the largest clip we've seen
	static int s_maxClip[MAX_BOT_WEAPONS] = {};
	if (ws->clip > s_maxClip[info->id])
		s_maxClip[info->id] = ws->clip;

	if (s_maxClip[info->id] <= 0)
		return 0.0f;

	return float(ws->clip) / float(s_maxClip[info->id]);
}

// Return true if active weapon has an empty clip
bool CBot::IsActiveWeaponClipEmpty() const
{
	const BotWeaponState *ws = GetWeaponState();
	if (ws && GetActiveWeapon() && ws->clip == 0)
		return true;

	return false;
}

bool CBot::HasWeaponAmmo(const BotWeaponInfo *info) const
{
	if (!info)
		return false;

	if (info->ammo1 < 0)
		return true;

	int total = TheBotWeapons.GetTotalAmmo(m_index, info);
	return total != 0;
}

// Return true if active weapon has no ammo at all
bool CBot::IsActiveWeaponOutOfAmmo() const
{
	const BotWeaponInfo *info = GetActiveWeapon();
	if (!info)
		return true;

	return !HasWeaponAmmo(info);
}

// HL doesn't tell clients a reload is in progress: assume it is while the
// clip stays empty for a short while after we pressed reload.
bool CBot::IsActiveWeaponReloading() const
{
	const float reloadDuration = 2.0f;
	if (gpGlobals->time - m_reloadTimestamp > reloadDuration)
		return false;

	const BotWeaponState *ws = GetWeaponState();
	if (!ws)
		return false;

	return ws->lastClipChange < m_reloadTimestamp;
}

bool CBot::IsActiveWeaponCanShootUnderwater() const
{
	const BotWeaponInfo *info = GetActiveWeapon();
	return info && info->firesUnderwater;
}

// Return true if looking thru weapon's scope
bool CBot::IsUsingScope() const
{
	// if our field of view is less than 90, we're looking thru a scope
	if (pev->fov > 0.0f && pev->fov < 90.0f)
		return true;

	return false;
}

void CBot::ExecuteCommand()
{
	unsigned char adjustedMSec;

	// Adjust msec to command time interval
	adjustedMSec = ThrottledMsec();

	unsigned short buttons = m_buttonFlags;
	if (IsCrouching())
		buttons |= IN_DUCK;

	// don't move if frozen state present
	if (pev->flags & FL_FROZEN)
		buttons = 0;

	// Run mimic command
	usercmd_t botCmd;
	if (!RunMimicCommand(botCmd))
	{
		botCmd.forwardmove = (pev->flags & FL_FROZEN) ? 0.0f : m_forwardSpeed;
		botCmd.sidemove    = (pev->flags & FL_FROZEN) ? 0.0f : m_strafeSpeed;
		botCmd.upmove      = (pev->flags & FL_FROZEN) ? 0.0f : m_verticalSpeed;
		botCmd.buttons     = buttons;
		botCmd.impulse     = 0;
		botCmd.viewangles  = pev->v_angle;
	}

	// player model is "munged"
	pev->angles = pev->v_angle;
	pev->angles.x /= -3.0f;

	// save the command time
	m_flPreviousCommandTime = gpGlobals->time;

	// Run the command
	g_engfuncs.pfnRunPlayerMove(edict(), botCmd.viewangles, botCmd.forwardmove, botCmd.sidemove, botCmd.upmove, botCmd.buttons, botCmd.impulse, adjustedMSec);

	// a jump/use/reload is a single press: don't hold it for the following frames
	m_buttonFlags &= ~(IN_JUMP | IN_USE | IN_RELOAD);
}

// Copy the movement of a human player (tsugibot_mimic <player index>)
bool CBot::RunMimicCommand(usercmd_t &botCmd)
{
	if (cv_bot_mimic.value <= 0)
		return false;

	if (cv_bot_mimic.value > gpGlobals->maxClients)
		return false;

	edict_t *pPlayer = UTIL_PlayerEdictByIndex((int)cv_bot_mimic.value);
	if (!pPlayer || IsPlayerBot(pPlayer) || !IsPlayerAlive(pPlayer))
		return false;

	// The engine doesn't keep the last usercmd of a client around for plugins,
	// so rebuild one from the player's current state.
	memset(&botCmd, 0, sizeof(botCmd));
	botCmd.viewangles = pPlayer->v.v_angle;
	botCmd.viewangles[YAW] += cv_bot_mimic_yaw_offset.value;
	botCmd.buttons = pPlayer->v.button;

	UTIL_MakeVectors(Vector(0, pPlayer->v.v_angle.y, 0));
	botCmd.forwardmove = DotProduct(pPlayer->v.velocity, gpGlobals->v_forward);
	botCmd.sidemove = DotProduct(pPlayer->v.velocity, gpGlobals->v_right);

	pev->fixangle = 0;
	return true;
}

void CBot::ResetCommand()
{
	m_forwardSpeed = 0.0f;
	m_strafeSpeed = 0.0f;
	m_verticalSpeed = 0.0f;
	m_buttonFlags = 0;
}

unsigned char CBot::ThrottledMsec() const
{
	int iNewMsec;

	// Estimate Msec to use for this command based on time passed from the previous command
	iNewMsec = int((gpGlobals->time - m_flPreviousCommandTime) * 1000);

	// Doh, bots are going to be slower than they should if this happens.
	// Upgrade that CPU or use less bots!
	if (iNewMsec > 255)
		iNewMsec = 255;

	if (iNewMsec < 1)
		iNewMsec = 1;

	return (unsigned char)iNewMsec;
}

// Do a "client command" - useful for selecting weapons, etc.
void CBot::ClientCommand(const char *cmd, const char *arg1, const char *arg2, const char *arg3)
{
	FakeClientCommand(edict(), cmd, arg1, arg2, arg3);
}

// Returns TRUE if given entity is our enemy
bool CBot::IsEnemy(edict_t *pEntity) const
{
	if (!pEntity)
		return false;

	// only Players (real and AI) can be enemies
	if (!(pEntity->v.flags & (FL_CLIENT | FL_FAKECLIENT)))
		return false;

	// corpses are no threat
	if (!IsPlayerAlive(pEntity))
		return false;

	// if they are on our team, they are our friends
	if (BotRelationship(pEntity) == BOT_TEAMMATE)
		return false;

	// yep, we hate 'em
	return true;
}

// Return number of enemies left alive
int CBot::GetEnemiesRemaining() const
{
	int count = 0;

	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer)
			continue;

		if (!IsEnemy(pPlayer))
			continue;

		count++;
	}

	return count;
}

// Return number of friends left alive
int CBot::GetFriendsRemaining() const
{
	int count = 0;

	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || pPlayer == m_pEdict)
			continue;

		if (IsEnemy(pPlayer))
			continue;

		if (!IsPlayerAlive(pPlayer))
			continue;

		count++;
	}

	return count;
}

bool CBot::IsLocalPlayerWatchingMe() const
{
	// avoid crash during spawn
	if (!pev)
		return false;

	edict_t *pPlayer = UTIL_GetLocalPlayer();
	if (!pPlayer)
		return false;

	// spectating us in first person or chase cam
	if (pPlayer->v.iuser1 != 0 && pPlayer->v.iuser2 == m_index)
	{
		switch (pPlayer->v.iuser1)
		{
		case OBS_CHASE_LOCKED:
		case OBS_CHASE_FREE:
		case OBS_IN_EYE:
			return true;
		}
	}

	return false;
}

void CBot::Print(const char *format, ...) const
{
	va_list varg;
	char buffer[1024];

	// prefix the message with the bot's name
	Q_snprintf(buffer, sizeof(buffer), "%s: ", STRING(pev->netname));
	SERVER_PRINT(buffer);

	va_start(varg, format);
	Q_vsnprintf(buffer, sizeof(buffer), format, varg);
	va_end(varg);

	SERVER_PRINT(buffer);
}

void CBot::PrintIfWatched(const char *format, ...) const
{
	if (!cv_bot_debug.value)
		return;

	if ((IsLocalPlayerWatchingMe() && (cv_bot_debug.value == 1 || cv_bot_debug.value == 3))
		|| (cv_bot_debug.value == 2 || cv_bot_debug.value == 4))
	{
		va_list varg;
		char buffer[1024];

		// prefix the message with the bot's name (this can be NULL if bot was just added)
		const char *name = pev ? STRING(pev->netname) : "(NULL pev)";
		Q_snprintf(buffer, sizeof(buffer), "%s: ", name ? name : "(NULL netname)");

		SERVER_PRINT(buffer);

		va_start(varg, format);
		Q_vsnprintf(buffer, sizeof(buffer), format, varg);
		va_end(varg);

		SERVER_PRINT(buffer);
	}
}

// ---------------------------------------------------------------------------
// Fake client commands
//
// The game DLL reads a client command through the engine's Cmd_Args /
// Cmd_Argv / Cmd_Argc. While a bot command runs, the plugin's engine hooks
// answer those calls from here instead (see plugin.cpp).
// ---------------------------------------------------------------------------
static bool s_isFakeCommand = false;
static int s_fakeArgc = 0;
static char s_fakeArgv[4][128];
static char s_fakeArgs[512];

void FakeClientCommand(edict_t *pBot, const char *cmd, const char *arg1, const char *arg2, const char *arg3)
{
	if (!pBot || !cmd || !cmd[0])
		return;

	const char *args[4] = { cmd, arg1, arg2, arg3 };

	s_fakeArgc = 0;
	s_fakeArgs[0] = '\0';

	for (int i = 0; i < 4 && args[i]; i++)
	{
		Q_strlcpy(s_fakeArgv[i], args[i], sizeof(s_fakeArgv[i]));
		s_fakeArgc++;

		if (i > 0)
		{
			if (i > 1)
				strncat(s_fakeArgs, " ", sizeof(s_fakeArgs) - strlen(s_fakeArgs) - 1);

			strncat(s_fakeArgs, args[i], sizeof(s_fakeArgs) - strlen(s_fakeArgs) - 1);
		}
	}

	s_isFakeCommand = true;
	MDLL_ClientCommand(pBot);
	s_isFakeCommand = false;
}

bool IsFakeClientCommandRunning()
{
	return s_isFakeCommand;
}

const char *FakeCmd_Args()
{
	return s_fakeArgs;
}

const char *FakeCmd_Argv(int argc)
{
	if (argc < 0 || argc >= s_fakeArgc)
		return "";

	return s_fakeArgv[argc];
}

int FakeCmd_Argc()
{
	return s_fakeArgc;
}

// Return true if our view is within angleTolerance degrees of the given position
bool CBot::IsLookingAtPosition(const Vector *pos, float angleTolerance) const
{
	Vector to = *pos - EyePosition();
	Vector idealAngle = UTIL_VecToAngles(to);

	idealAngle.x = 360.0 - idealAngle.x;

	float deltaYaw = NormalizeAngle(idealAngle.y - pev->v_angle.y);
	float deltaPitch = NormalizeAngle(idealAngle.x - pev->v_angle.x);

	return (Q_abs(deltaYaw) < angleTolerance
		&& Q_abs(deltaPitch) < angleTolerance);
}

// Return true if the given point is inside our field of view (2D, like CBaseEntity::FInViewCone)
bool CBot::InViewCone(const Vector *pos) const
{
	const float fieldOfView = 0.5f;	// cos(60)

	Vector2D forward(BotCOS(pev->v_angle.y), BotSIN(pev->v_angle.y));
	Vector2D toPos = (*pos - pev->origin).Make2D();
	toPos.NormalizeInPlace();

	return DotProduct(toPos, forward) > fieldOfView;
}
