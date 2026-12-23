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

	m_flNextFullBotThink = 0.0f;
	m_frameAccumulator = g_flBotCommandInterval;
	m_msecVal = (unsigned char)(g_flBotCommandInterval * 1000.0f);
	m_isRunning = true;
	m_isCrouching = false;
	m_forwardSpeed = 0.0f;
	m_strafeSpeed = 0.0f;
	m_verticalSpeed = 0.0f;
	m_buttonFlags = 0;
	m_heldButtons = 0;
	m_blockedButtons = 0;
	m_blockedButtonsUntil = 0.0f;
	m_jumpTimestamp = 0.0f;
	m_postureStackIndex = 0;
	m_reloadTimestamp = 0.0f;
	m_longJumpPending = false;
	m_longJumpDucked = false;
	m_longJumpTimestamp = 0.0f;
	m_kickJumpPending = false;
	m_kickJumpRequestTimestamp = 0.0f;
	m_kickJumpTimestamp = 0.0f;
}

// Prepare bot for action
bool CBot::Initialize(const BotProfile *profile, edict_t *pEdict)
{
	m_profile = profile;
	m_pEdict = pEdict;
	m_index = ENTINDEX(pEdict);
	pev = &pEdict->v;

	// tick on the next frame
	m_frameAccumulator = g_flBotCommandInterval;
	return true;
}

void CBot::Spawn()
{
	// Make sure everyone knows we are a bot
	pev->flags |= (FL_CLIENT | FL_FAKECLIENT);

	m_flNextFullBotThink = gpGlobals->time + g_flBotFullThinkInterval;

	m_isRunning = true;
	m_isCrouching = false;
	m_postureStackIndex = 0;

	m_jumpTimestamp = 0.0f;
	m_reloadTimestamp = 0.0f;
	m_longJumpPending = false;
	m_longJumpDucked = false;
	m_longJumpTimestamp = 0.0f;
	m_kickJumpPending = false;
	m_kickJumpRequestTimestamp = 0.0f;
	m_kickJumpTimestamp = 0.0f;

	// Command interface variable initialization
	ResetCommand();
	m_heldButtons = 0;
	m_blockedButtons = 0;
	m_blockedButtonsUntil = 0.0f;

	// Allow derived classes to setup at spawn time
	SpawnBot();
}

// One AI tick, run by the bot manager at a fixed rate (see NextThinkTick).
// Upkeep and the movement command run every tick (30Hz, as in CSBot); the
// full update runs at 10Hz.
void CBot::BotThink()
{
	Upkeep();

	if (gpGlobals->time >= m_flNextFullBotThink)
	{
		m_flNextFullBotThink = gpGlobals->time + g_flBotFullThinkInterval;

		ResetCommand();
		Update();
	}

	ExecuteCommand();
}

// Bot think timing, ported from jk_botti (BotThinkUpdateFrameTiming and
// StartFrame). Every command used to carry the time since the previous one
// truncated to whole milliseconds, so the fraction was lost on every frame.
// pfnRunPlayerMove advances the player's animation by that msec, so a bot
// on a fast server (1.5ms frames sent as 1ms, ...) animated and moved
// slower than real time. Instead, bots now think at a fixed rate, send a
// whole msec and carry the leftover fraction over to the next tick.

// Returns true if a tick is due, and consumes its time
bool CBot::NextThinkTick()
{
	if (m_frameAccumulator < g_flBotCommandInterval)
		return false;

	m_frameAccumulator -= g_flBotCommandInterval;
	UpdateFrameTiming();
	return true;
}

// Call after a frame with ticks: spreads bots over different server frames
void CBot::JitterThinkTime()
{
	m_frameAccumulator -= g_flBotCommandInterval * RANDOM_FLOAT(-0.05f, 0.05f);
}

// Pick the msec for this tick's command
void CBot::UpdateFrameTiming()
{
	const float msec = g_flBotCommandInterval * 1000.0f;

	if (msec < 1.0f)
	{
		// too small for the engine: simulate 1ms, putting us ahead
		m_msecVal = 1;
		m_frameAccumulator += g_flBotCommandInterval - 0.001f;
		return;
	}

	if (msec > 100.0f)
	{
		// too large for the engine: simulate 100ms, the rest is owed to the next tick
		m_msecVal = 100;
		m_frameAccumulator += g_flBotCommandInterval - 0.1f;
		return;
	}

	// send the whole milliseconds, and keep the fraction so it isn't lost
	const float msWhole = floorf(msec);
	m_msecVal = (unsigned char)msWhole;
	m_frameAccumulator += (msec - msWhole) / 1000.0f;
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

void CBot::BlockButtons(unsigned short buttons, float duration)
{
	m_blockedButtons = buttons;
	m_blockedButtonsUntil = gpGlobals->time + duration;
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

	// -1 = infinite. Some weapons need more than one round to fire at all
	// (the gauss primary takes 2): with less they only click.
	int total = TheBotWeapons.GetTotalAmmo(m_index, info);
	return total < 0 || total >= Q_max(info->ammoPerShot, 1);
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
	// msec for this tick, chosen by UpdateFrameTiming()
	const unsigned char adjustedMSec = m_msecVal;

	// a held button must never keep a dead bot from respawning
	unsigned short buttons = m_buttonFlags;
	if (IsAlive())
		buttons |= m_heldButtons;

	if (gpGlobals->time < m_blockedButtonsUntil)
		buttons &= ~m_blockedButtons;

	if (IsCrouching())
		buttons |= IN_DUCK;

	// don't move if frozen state present
	if (pev->flags & FL_FROZEN)
		buttons = 0;

	// Run mimic command
	usercmd_t botCmd;
	bool launched = false;
	bool kicked = false;
	if (!RunMimicCommand(botCmd))
	{
		botCmd.forwardmove = (pev->flags & FL_FROZEN) ? 0.0f : m_forwardSpeed;
		botCmd.sidemove    = (pev->flags & FL_FROZEN) ? 0.0f : m_strafeSpeed;
		botCmd.upmove      = (pev->flags & FL_FROZEN) ? 0.0f : m_verticalSpeed;
		botCmd.buttons     = buttons;
		botCmd.impulse     = 0;
		botCmd.viewangles  = pev->v_angle;

		if (StartLongJump(botCmd))
			launched = true;
		else if (StartKickJump(botCmd))
			kicked = true;
		else if (IsKickFlying())
		{
			// The arc was checked as it is. Steering against a kick this fast
			// (to follow a new path, say) would drop us short of the landing.
			botCmd.forwardmove = 0.0f;
			botCmd.sidemove = 0.0f;
			botCmd.buttons &= ~IN_DUCK;
		}

		// Only StartLongJump() may long jump: with the module, any jump
		// pressed together with a fresh duck long jumps, in a direction
		// nobody checked. Duck a command later instead.
		if (!launched && (botCmd.buttons & IN_JUMP) && (botCmd.buttons & IN_DUCK) && (!(pev->button & IN_DUCK) || pev->flDuckTime > 0.0f))
			botCmd.buttons &= ~IN_DUCK;
	}

	// player model is "munged"
	pev->angles = pev->v_angle;
	pev->angles.x /= -3.0f;

	// Run the command
	const Vector aimAngles = pev->v_angle;
	g_engfuncs.pfnRunPlayerMove(edict(), botCmd.viewangles, botCmd.forwardmove, botCmd.sidemove, botCmd.upmove, botCmd.buttons, botCmd.impulse, adjustedMSec);

	if (launched || kicked)
	{
		// the view only turned for the launch: keep aiming where we were
		pev->v_angle = aimAngles;
		pev->angles = aimAngles;
		pev->angles.x /= -3.0f;
	}

	if (kicked)
	{
		// The weapon fires within the command, after the movement: we already
		// have the speed it gave us. Without it we are still running.
		const float minKickUpSpeed = 180.0f;
		const bool thrown = IsAlive() && pev->velocity.z > minKickUpSpeed;
		if (thrown)
		{
			m_longJumpTimestamp = gpGlobals->time;
			m_jumpTimestamp = gpGlobals->time;
			m_kickJumpTimestamp = gpGlobals->time;
		}

		OnKickJumpFired(thrown);
	}

	if (launched)
	{
		m_longJumpTimestamp = gpGlobals->time;
		m_jumpTimestamp = gpGlobals->time;
		OnLongJumpStarted();
	}

	// a jump/use/reload is a single press: don't hold it for the following frames
	m_buttonFlags &= ~(IN_JUMP | IN_USE | IN_RELOAD);
}

void CBot::LongJump(float yaw)
{
	m_longJumpPending = true;
	m_longJumpYaw = yaw;
	m_longJumpRequestTimestamp = gpGlobals->time;
}

// Turn a pending LongJump() into this command. The game (pm_shared PM_Jump)
// long jumps when jump is pressed while ducking, the duck press is less than
// a second old, the player moves faster than 50 and the "slj" physics key is
// 1. It launches along the view (pitch included), so the view is levelled and
// turned to the jump direction for the jump command.
//
// Duck goes down one command before jump. Pressing both in the same command
// long jumps too, but the game DLL picks the jump animation in PreThink,
// before the movement code has seen the duck: CBasePlayer::Jump() only plays
// the long jump (ACT_LEAP) animation when pev->flDuckTime is already set.
bool CBot::StartLongJump(usercmd_t &cmd)
{
	if (!m_longJumpPending)
		return false;

	// a jump the bot couldn't start soon after asking was checked against a
	// position it has left by now
	const float maxDelay = 0.2f;
	if (gpGlobals->time - m_longJumpRequestTimestamp > maxDelay || !IsAlive() || (pev->flags & FL_FROZEN))
	{
		m_longJumpPending = false;
		m_longJumpDucked = false;
		return false;
	}

	if (!m_longJumpDucked)
	{
		// duck must be a new press, on the ground, standing up
		if (!(pev->flags & FL_ONGROUND) || (pev->flags & FL_DUCKING) || (pev->button & (IN_DUCK | IN_JUMP)))
			return false;

		if (pev->velocity.Length() <= 50.0f)
			return false;

		// a plain jump now would leave the ground before the long jump
		cmd.buttons &= ~IN_JUMP;
		cmd.buttons |= IN_DUCK;
		m_longJumpDucked = true;
		return false;
	}

	// now jump, with duck still down from the last command
	m_longJumpPending = false;
	m_longJumpDucked = false;

	if (!(pev->flags & FL_ONGROUND) || !(pev->button & IN_DUCK) || (pev->button & IN_JUMP) || pev->flDuckTime <= 0.0f)
		return false;

	if (pev->velocity.Length() <= 50.0f)
		return false;

	// we moved during the duck command: the jump must still be safe from here
	if (!IsLongJumpSafe(m_longJumpYaw))
		return false;

	cmd.viewangles = Vector(0.0f, m_longJumpYaw, 0.0f);
	cmd.forwardmove = GetMoveSpeed();
	cmd.sidemove = 0.0f;

	// a shot fired now would go where we jump, not at the target (buttons
	// held to charge a weapon stay down)
	cmd.buttons &= ~((m_buttonFlags & ~m_heldButtons) & (IN_ATTACK | IN_ATTACK2));
	cmd.buttons |= IN_DUCK | IN_JUMP;

	return true;
}

void CBot::KickJump()
{
	m_kickJumpPending = true;
	m_kickJumpRequestTimestamp = gpGlobals->time;
}

bool CBot::IsKickFlying()
{
	if (m_kickJumpTimestamp <= 0.0f)
		return false;

	// the ground flag is still set for a moment after the shot
	const float leaveGroundTime = 0.1f;
	const float maxAirTime = 2.0f;
	const float elapsed = gpGlobals->time - m_kickJumpTimestamp;

	if (elapsed > maxAirTime || pev->waterlevel >= 2 || pev->movetype == MOVETYPE_FLY
		|| (elapsed > leaveGroundTime && (pev->flags & FL_ONGROUND)))
	{
		m_kickJumpTimestamp = 0.0f;
		return false;
	}

	return true;
}

// Turn a pending KickJump() into this command
bool CBot::StartKickJump(usercmd_t &cmd)
{
	if (!m_kickJumpPending)
		return false;

	const float maxDelay = 0.2f;
	if (gpGlobals->time - m_kickJumpRequestTimestamp > maxDelay || !IsAlive() || (pev->flags & FL_FROZEN))
	{
		m_kickJumpPending = false;
		return false;
	}

	Vector viewAngles;
	if (!GetKickJumpView(&viewAngles))
		return false;

	m_kickJumpPending = false;

	// keep running the way we were going while the view turns
	Vector heading(pev->velocity.x, pev->velocity.y, 0.0f);
	if (heading.Length() > 1.0f)
		heading = heading.Normalize();

	UTIL_MakeVectors(Vector(0.0f, viewAngles.y, 0.0f));
	cmd.forwardmove = DotProduct(heading, gpGlobals->v_forward) * GetMoveSpeed();
	cmd.sidemove = DotProduct(heading, gpGlobals->v_right) * GetMoveSpeed();
	cmd.viewangles = viewAngles;

	// letting go of the charge button fires
	cmd.buttons &= ~(IN_ATTACK | IN_ATTACK2 | IN_JUMP | IN_DUCK);
	return true;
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

	// monsters: hostile ones are enemies (see monster_awareness.h)
	if (IsMonsterEdict(pEntity))
		return Monster_IsHostile(pEntity, m_pEdict);

	// otherwise only Players (real and AI) can be enemies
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

	// and the monsters we know are after us
	for (int i = 0; i < Monsters_Count(); i++)
	{
		if (Monster_IsHostile(Monsters_Get(i), m_pEdict, false))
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
