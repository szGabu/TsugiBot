// bot_weapons.h - mod-agnostic weapon knowledge.
//
// A Metamod plugin can't look inside the game DLL's weapon classes, so the
// bots learn about weapons the same way the HUD does: from the standard
// HL user messages.
//   WeaponList -> weapon name, id, ammo types, slot (sent once per client)
//   CurWeapon  -> active weapon id and its clip (sent to the owner)
//   AmmoX      -> reserve ammo per ammo type (sent to the owner)
// On top of that, a small name table classifies the stock Half-Life and
// Opposing Force weapons; anything unknown is classified from its HUD slot.

#pragma once

enum { MAX_BOT_WEAPONS = 64, MAX_BOT_AMMO_SLOTS = 32 };

enum WeaponClassType
{
	WEAPONCLASS_NONE = 0,
	WEAPONCLASS_MELEE,		// crowbar, knife, wrench
	WEAPONCLASS_PISTOL,		// handguns
	WEAPONCLASS_SHOTGUN,	// close range spread
	WEAPONCLASS_AUTOMATIC,	// SMGs, machine guns, beam weapons
	WEAPONCLASS_SNIPER,		// long range, slow
	WEAPONCLASS_EXPLOSIVE,	// launchers: never at close range
	WEAPONCLASS_GRENADE,	// thrown
	WEAPONCLASS_TRAP,		// satchels, mines, critters: not a combat weapon
	WEAPONCLASS_TOOL,		// grapple and the like: never used to fight

	NUM_WEAPON_CLASSES
};

// How a weapon that charges up is fired: hold a button to charge, let go to
// fire. All times are seconds since the button went down.
struct BotWeaponCharge
{
	int button;					// button that charges (IN_ATTACK2), 0 = no charged fire
	float fullChargeTime;		// time to a full charge in multiplayer
	float fullChargeTimeSP;		// same in single player, 0 = same as multiplayer
	float maxHoldTime;			// never hold longer than this (the weapon hurts its owner past it)
	int minAmmo;				// ammo a full charge uses; with less, tap the primary fire
	float minRange;				// closer than this, tap the primary fire instead
	float maxWallThickness;		// a charged shot goes through walls up to this thick, 0 = never

	bool IsValid() const { return button != 0 && fullChargeTime > 0.0f; }
	float GetFullChargeTime() const;	// for the current game mode
};

// A weapon's other fire mode, and when it beats the primary fire. The bot
// presses the button while the enemy is between minRange and maxRange and the
// weapon has what the mode needs.
struct BotWeaponAltFire
{
	int button;					// button for this mode (IN_ATTACK2), 0 = none
	float minRange;				// use it from this range...
	float maxRange;				// ...up to this one
	int minClip;				// rounds it takes from the clip (double barrel: 2), 0 = any
	bool usesAmmo2;				// fires the secondary ammo type (AR grenades): only with some left
	float projectileSpeed;		// lobbed projectile: aim above the target to land it, 0 = hitscan
	float projectileGravity;	// the projectile's gravity, as a fraction of sv_gravity

	bool IsValid() const { return button != 0 && maxRange > 0.0f; }
};

// WeaponList flag (dlls/weapons.h): grenades, satchels, tripmines and snarks
enum { WEAPONFLAG_LIMITINWORLD = 8 };

struct BotWeaponInfo
{
	bool valid;
	char name[64];			// "weapon_shotgun"
	int id;
	int ammo1;				// ammo type index, -1 = none
	int maxAmmo1;
	int ammo2;
	int maxAmmo2;
	int slot;				// HUD bucket, 0 based
	int position;
	int flags;

	WeaponClassType weaponClass;
	float minRange;			// never use closer than this (splash damage)
	float maxRange;			// pointless further than this
	float idealRange;		// where it performs best
	int priority;			// higher = preferred
	bool isAutomatic;		// hold the trigger
	bool firesUnderwater;
	BotWeaponCharge charge;	// charged fire, if the weapon has one
	BotWeaponAltFire altFire;	// other fire mode, if the bot should use one
	int ammoPerShot;		// the primary fire won't go off with less ammo than this (gauss: 2)
};

// Weapon state of one player, as reported to that player's client
struct BotWeaponState
{
	int activeId;			// weapon id from CurWeapon, 0 = none
	int clip;				// rounds in clip, -1 = weapon doesn't use clips
	int ammo[MAX_BOT_AMMO_SLOTS];
	float lastClipChange;

	void Reset();
};

class BotWeaponDatabase
{
public:
	BotWeaponDatabase();

	void Reset();	// map change: forget per-player state (weapon list stays)

	const BotWeaponInfo *GetInfo(int id) const;
	const BotWeaponInfo *GetInfo(const char *name) const;

	BotWeaponState *GetState(int playerIndex);

	// user message handlers (called by the message tracker)
	void OnWeaponList(const char *name, int ammo1, int max1, int ammo2, int max2, int slot, int position, int id, int flags);
	void OnCurWeapon(int playerIndex, int state, int id, int clip);
	void OnAmmoX(int playerIndex, int ammoIndex, int amount);

	// does the player own this weapon id (from pev->weapons, ids < 32 only)
	static bool HasWeapon(const edict_t *pPlayer, int id);

	// how many rounds the player has for the given weapon (clip + reserve), -1 = infinite
	int GetTotalAmmo(int playerIndex, const BotWeaponInfo *info) const;

private:
	void Classify(BotWeaponInfo *info);

	BotWeaponInfo m_info[MAX_BOT_WEAPONS];
	BotWeaponState m_state[33];
};

extern BotWeaponDatabase TheBotWeapons;

// The weapon the given player is holding, as far as we know
inline const BotWeaponInfo *GetPlayerActiveWeaponInfo(edict_t *pPlayer)
{
	BotWeaponState *state = TheBotWeapons.GetState(ENTINDEX(pPlayer));
	return state ? TheBotWeapons.GetInfo(state->activeId) : nullptr;
}

// ---------------------------------------------------------------------------
// User message tracking (hooked from the engine function table)
// ---------------------------------------------------------------------------
void BotMessages_OnRegUserMsg(const char *name, int msgId);
void BotMessages_LookupIds();
void BotMessages_Begin(int msg_dest, int msg_type, const float *pOrigin, edict_t *ed);
void BotMessages_End();
void BotMessages_WriteInt(int value);
void BotMessages_WriteFloat(float value);
void BotMessages_WriteString(const char *value);
