// bot.h - CBot, the body of a bot.
//
// Ported from ReGameDLL_CS game_shared/bot/bot.h. In ReGameDLL, CBot derives
// from CBasePlayer; a Metamod plugin can't do that, so CBot wraps the fake
// client's edict instead and drives it through pfnRunPlayerMove. Weapon
// state comes from BotWeaponDatabase (see bot_weapons.h).

#pragma once

#include "bot/game_event.h"
#include "bot/bot_weapons.h"
#include "bot/monster_awareness.h"

const float g_flBotCommandInterval = 1.0f / 30.0f;
const float g_flBotFullThinkInterval = 1.0f / 10.0f;

class BotProfile;

// Safe reference to an entity: becomes NULL when the entity is freed or reused.
template <typename T = edict_t>
class EntityHandle
{
public:
	EntityHandle() : m_edict(nullptr), m_serial(0) {}
	EntityHandle(edict_t *pEdict) { Set(pEdict); }

	edict_t *Get() const
	{
		if (!m_edict || m_edict->free || m_edict->serialnumber != m_serial)
			return nullptr;

		return m_edict;
	}

	void Set(edict_t *pEdict)
	{
		m_edict = pEdict;
		m_serial = pEdict ? pEdict->serialnumber : 0;
	}

	operator edict_t *() const { return Get(); }
	edict_t *operator->() const { return Get(); }
	EntityHandle &operator=(edict_t *pEdict) { Set(pEdict); return *this; }
	bool IsValid() const { return Get() != nullptr; }

private:
	edict_t *m_edict;
	int m_serial;
};

class CBot
{
public:
	CBot();
	virtual ~CBot() {}

	// The CS bot lived in zero-filled entity private data and relies on
	// members it never initializes starting out as zero: keep that guarantee.
	static void *operator new(size_t size)
	{
		void *p = calloc(1, size);
		if (!p)
			abort();
		return p;
	}
	static void operator delete(void *p) { free(p); }

	// ---- entity access (what CBasePlayer used to provide) ----
	edict_t *edict() const { return m_pEdict; }
	int entindex() const { return m_index; }
	bool IsAlive() const { return IsPlayerAlive(m_pEdict); }
	Vector EyePosition() const { return pev->origin + pev->view_ofs; }
	Vector Center() const { return (pev->absmin + pev->absmax) * 0.5f; }
	int GetTeam() const { return GetPlayerTeam(m_pEdict); }
	const char *GetPlayerName() const { return STRING(pev->netname); }
	bool IsBot() const { return true; }

	entvars_t *pev;

	virtual bool Initialize(const BotProfile *profile, edict_t *pEdict);	// bind to the fake client
	virtual void Spawn();						// invoked when the fake client (re)spawns

	virtual void SpawnBot() = 0;
	virtual void Upkeep() = 0;					// lightweight maintenance, invoked frequently
	virtual void Update() = 0;					// heavyweight algorithms, invoked less often

	// invoked by the bot manager when the engine tells us what happened
	virtual void OnTakeDamage(edict_t *pAttacker, float flDamage) {}
	virtual void OnKilled(edict_t *pKiller) {}

	virtual void Run();
	virtual void Walk();
	virtual void Crouch();
	virtual void StandUp();
	virtual void MoveForward();
	virtual void MoveBackward();
	virtual void StrafeLeft();
	virtual void StrafeRight();

	#define MUST_JUMP true
	virtual bool Jump(bool mustJump = false);	// returns true if jump was started

	virtual void ClearMovement();				// zero any MoveForward(), Jump(), etc

	// Long jump (HL long jump module): the next command presses duck and jump
	// together with the view turned to 'yaw', which is where the game launches
	// the player. The view turns back right after, so aiming isn't disturbed.
	// The request expires if the jump can't start within a short time.
	void LongJump(float yaw);
	bool IsLongJumpPending() const { return m_longJumpPending; }
	float GetLongJumpTimestamp() const { return m_longJumpTimestamp; }	// when the last long jump started
	virtual void OnLongJumpStarted() {}
	virtual bool IsLongJumpSafe(float yaw) const { return true; }	// checked again right before launching

	// Kick jump: fire a charged weapon that pushes the shooter back (the HL
	// gauss) so that the push throws us. The held charge button goes up for the
	// next command that GetKickJumpView() allows, with the view turned to the
	// angles it gives for that command only. Expires like a long jump does.
	void KickJump();
	bool IsKickJumpPending() const { return m_kickJumpPending; }
	virtual bool GetKickJumpView(Vector *viewAngles) { return false; }	// asked right before firing: where to shoot, or false if it isn't safe
	virtual void OnKickJumpFired(bool launched) {}						// the shot went off: did it throw us
	bool IsKickFlying();												// in the air from a kick jump

	// Invoke "use" key
	virtual void UseEnvironment();

	// Weapon interface
	virtual void PrimaryAttack();
	virtual void ClearPrimaryAttack();
	virtual void TogglePrimaryAttack();
	virtual void SecondaryAttack();
	virtual void Reload();

	// Press buttons for this command, like PrimaryAttack() does for IN_ATTACK
	void PressButtons(unsigned short buttons) { m_buttonFlags |= buttons; }

	// Keep buttons down across commands until told otherwise (charging a
	// weapon). Unlike the other buttons, ResetCommand() doesn't release them.
	void HoldButtons(unsigned short buttons) { m_heldButtons = buttons; }
	unsigned short GetHeldButtons() const { return m_heldButtons; }

	// Keep buttons up for a while, whatever else asks for them
	void BlockButtons(unsigned short buttons, float duration);

	virtual void OnEvent(GameEventType event, edict_t *pEntity = nullptr, edict_t *pOther = nullptr) {}

	virtual bool IsVisible(const Vector *pos, bool testFOV = false) const = 0;
	virtual bool IsVisible(edict_t *pPlayer, bool testFOV = false, unsigned char *visParts = nullptr) const = 0;

	enum VisiblePartType : unsigned char
	{
		NONE       = 0x00,
		CHEST      = 0x01,
		HEAD       = 0x02,
		LEFT_SIDE  = 0x04,	// the left side of the object from our point of view (not their left side)
		RIGHT_SIDE = 0x08,	// the right side of the object from our point of view (not their right side)
		FEET       = 0x10
	};

	virtual bool IsEnemyPartVisible(VisiblePartType part) const = 0;

	virtual bool IsPlayerFacingMe(edict_t *pOther) const;
	bool IsLookingAtPosition(const Vector *pos, float angleTolerance = 20.0f) const;
	bool InViewCone(const Vector *pos) const;	// is the point within our ~120 degree field of view
	virtual bool IsPlayerLookingAtMe(edict_t *pOther) const;
	virtual void ExecuteCommand();
	virtual void SetModel(const char *modelName);

	unsigned int GetID() const { return m_id; }
	bool IsRunning() const { return m_isRunning; }
	bool IsCrouching() const { return m_isCrouching; }
	bool IsOnLadder() const { return pev->movetype == MOVETYPE_FLY; }

	void PushPostureContext();
	void PopPostureContext();

	bool IsJumping();
	float GetJumpTimestamp() const { return m_jumpTimestamp; }

	// ---- weapons (from BotWeaponDatabase) ----
	const BotWeaponInfo *GetActiveWeapon() const;
	const BotWeaponState *GetWeaponState() const;
	float GetActiveWeaponAmmoRatio() const;
	bool IsActiveWeaponClipEmpty() const;
	bool IsActiveWeaponOutOfAmmo() const;
	bool IsActiveWeaponReloading() const;
	bool IsActiveWeaponCanShootUnderwater() const;
	bool IsActiveWeaponRecoilHigh() const;
	bool IsUsingScope() const;
	bool HasWeaponAmmo(const BotWeaponInfo *info) const;	// true if we can fire it

	bool IsEnemy(edict_t *pEntity) const;
	int GetEnemiesRemaining() const;
	int GetFriendsRemaining() const;

	bool IsLocalPlayerWatchingMe() const;
	void Print(const char *format, ...) const;
	void PrintIfWatched(const char *format, ...) const;

	void BotThink();			// one AI tick: upkeep, full update when due, then a movement command

	// Fixed-rate think timing (ported from jk_botti). The manager adds each
	// server frame's duration with AddFrameTime(), then runs one tick per
	// NextThinkTick() that returns true.
	void AddFrameTime(float frameDelta) { m_frameAccumulator += frameDelta; }
	bool NextThinkTick();
	void JitterThinkTime();
	bool IsNetClient() const { return false; }

	const BotProfile *GetProfile() const { return m_profile; }

	enum BotRelationshipTeam : unsigned char
	{
		BOT_TEAMMATE = 0,
		BOT_ENEMY
	};

	BotRelationshipTeam BotRelationship(edict_t *pTarget) const;

	// execute a client command as this bot ("weapon_shotgun", "say hi", ...)
	void ClientCommand(const char *cmd, const char *arg1 = nullptr, const char *arg2 = nullptr, const char *arg3 = nullptr);

protected:
	const BotProfile *m_profile;
	edict_t *m_pEdict;
	int m_index;

	float m_reloadTimestamp;	// when we last pressed reload

	void ResetCommand();

private:
	void UpdateFrameTiming();
	bool RunMimicCommand(usercmd_t &botCmd);

	// return the speed at which we should move
	float GetMoveSpeed();

	unsigned int m_id;
	static unsigned int m_nextID;

	// Think mechanism variables
	float m_flNextFullBotThink;
	float m_frameAccumulator;		// game time owed to this bot, in seconds
	unsigned char m_msecVal;		// msec of the command sent this tick

	bool m_isRunning;
	bool m_isCrouching;
	float m_forwardSpeed;
	float m_strafeSpeed;
	float m_verticalSpeed;

	// bitfield of movement buttons
	unsigned short m_buttonFlags;
	unsigned short m_heldButtons;		// see HoldButtons()
	unsigned short m_blockedButtons;	// see BlockButtons()
	float m_blockedButtonsUntil;
	float m_jumpTimestamp;

	bool StartLongJump(usercmd_t &cmd);

	bool m_longJumpPending;			// see LongJump()
	bool m_longJumpDucked;			// duck went down for the pending long jump
	float m_longJumpYaw;
	float m_longJumpRequestTimestamp;
	float m_longJumpTimestamp;

	bool StartKickJump(usercmd_t &cmd);

	bool m_kickJumpPending;			// see KickJump()
	float m_kickJumpRequestTimestamp;
	float m_kickJumpTimestamp;		// when the last one started, 0 = landed

	struct PostureContext
	{
		bool isRunning;
		bool isCrouching;
	};

	enum { MAX_POSTURE_STACK = 8 };
	PostureContext m_postureStack[MAX_POSTURE_STACK];
	int m_postureStackIndex;
};

inline void CBot::SetModel(const char *modelName)
{
	SET_CLIENT_KEYVALUE(entindex(), GET_INFOKEYBUFFER(edict()), (char *)"model", (char *)modelName);
}

inline float CBot::GetMoveSpeed()
{
	float speed = pev->maxspeed;

	// Half-Life never sets a player's maxspeed: the engine then uses sv_maxspeed
	if (speed <= 0.0f)
	{
		static cvar_t *sv_maxspeed = nullptr;
		if (!sv_maxspeed)
			sv_maxspeed = CVAR_GET_POINTER("sv_maxspeed");

		speed = (sv_maxspeed && sv_maxspeed->value > 0.0f) ? sv_maxspeed->value : 320.0f;
	}

	if (m_isRunning || m_isCrouching)
		return speed;

	return 0.4f * speed;
}

inline void CBot::Run()
{
	m_isRunning = true;
}

inline void CBot::Walk()
{
	m_isRunning = false;
}

inline bool CBot::IsActiveWeaponRecoilHigh() const
{
	// HL weapons recoil through punchangle
	return pev->punchangle.Length() > 3.0f;
}

inline void CBot::PushPostureContext()
{
	if (m_postureStackIndex == MAX_POSTURE_STACK)
	{
		PrintIfWatched("PushPostureContext() overflow error!\n");
		return;
	}

	m_postureStack[m_postureStackIndex].isRunning = m_isRunning;
	m_postureStack[m_postureStackIndex].isCrouching = m_isCrouching;
	m_postureStackIndex++;
}

inline void CBot::PopPostureContext()
{
	if (m_postureStackIndex == 0)
	{
		PrintIfWatched("PopPostureContext() underflow error!\n");
		m_isRunning = true;
		m_isCrouching = false;
		return;
	}

	m_postureStackIndex--;
	m_isRunning = m_postureStack[m_postureStackIndex].isRunning;
	m_isCrouching = m_postureStack[m_postureStackIndex].isCrouching;
}

inline bool CBot::IsPlayerFacingMe(edict_t *pOther) const
{
	Vector toOther = pOther->v.origin - pev->origin;
	UTIL_MakeVectors(CombatantFacingAngles(pOther));
	Vector otherDir = gpGlobals->v_forward;

	if (otherDir.x * toOther.x + otherDir.y * toOther.y < 0.0f)
		return true;

	return false;
}

inline bool CBot::IsPlayerLookingAtMe(edict_t *pOther) const
{
	Vector toOther = pOther->v.origin - pev->origin;
	toOther.NormalizeInPlace();

	UTIL_MakeVectors(CombatantFacingAngles(pOther));
	Vector otherDir = gpGlobals->v_forward;

	// other player must be pointing nearly right at us to be "looking at" us
	const float lookAtCos = 0.9f;
	if (otherDir.x * toOther.x + otherDir.y * toOther.y < -lookAtCos)
	{
		Vector vec(::EyePosition(pOther));
		if (IsVisible(&vec))
			return true;
	}

	return false;
}

inline CBot::BotRelationshipTeam CBot::BotRelationship(edict_t *pTarget) const
{
	return ArePlayersTeammates(m_pEdict, pTarget) ? BOT_TEAMMATE : BOT_ENEMY;
}

// Run a client command on behalf of a fake client (hooks Cmd_Argv & co.)
void FakeClientCommand(edict_t *pBot, const char *cmd, const char *arg1 = nullptr, const char *arg2 = nullptr, const char *arg3 = nullptr);
bool IsFakeClientCommandRunning();
const char *FakeCmd_Args();
const char *FakeCmd_Argv(int argc);
int FakeCmd_Argc();
