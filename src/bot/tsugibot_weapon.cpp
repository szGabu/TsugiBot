// tsugibot_weapon.cpp - weapon selection, aiming and firing for CTsugiBot.
//
// Based on ReGameDLL_CS dlls/bot/cs_bot_weapon.cpp (GPL v2+, see README).
// The CS version switches on hard coded CS weapon ids. Here every weapon is
// described by a BotWeaponInfo learned from the mod's WeaponList messages and
// classified by name or HUD slot, so any Half-Life mod's arsenal works.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"

// Fire our active weapon towards our current enemy
// NOTE: Aiming our weapon is handled in RunBotUpkeep()
void CTsugiBot::FireWeaponAtEnemy()
{
	edict_t *pEnemy = GetEnemy();
	if (!pEnemy)
	{
		StopRapidFire();
		return;
	}

	const BotWeaponInfo *weapon = GetActiveWeapon();

	// a charge in progress is aimed and released by UpdateChargedFire()
	if (IsChargingWeapon())
		return;

	if (IsUsingSniperRifle())
	{
		// if we're using a sniper rifle, don't fire until we are standing still, are zoomed in, and not rapidly moving our view
		if (!IsNotMoving())
			return;
	}

	if (gpGlobals->time > m_fireWeaponTimestamp && GetTimeSinceAcquiredCurrentEnemy() >= GetProfile()->GetAttackDelay() && GetTimeSinceAcquiredCurrentEnemy() >= GetSurpriseDelay())
	{
		ClearSurpriseDelay();

		if (!IsActiveWeaponReloading()
			&& !IsActiveWeaponClipEmpty()
			&& IsEnemyVisible())
		{
			// we have a clear shot - pull trigger if we are aiming at enemy
			float rangeToEnemy = (m_aimSpot - pev->origin).Length2D();

			// aim more precisely with a sniper rifle
			// because rifles' bullets spray, dont have to be very precise
			const float halfSize = (IsUsingSniperRifle()) ? HalfHumanWidth : 2.0f * HalfHumanWidth;

			if (IsAimOnTarget(m_aimSpot, halfSize))
			{
				bool doAttack = true;

				// don't fire if a teammate is blocking our line of fire: with friendly
				// fire we'd hurt him, without it we'd waste the shot
				if (IsFriendInLineOfFire())
					doAttack = false;

				// never fire a splash damage weapon at point blank range
				if (weapon && weapon->minRange > 0.0f && rangeToEnemy < weapon->minRange)
				{
					doAttack = false;
					EquipBestWeapon(MUST_EQUIP);
				}

				if (doAttack)
				{
					// if we are using a melee weapon, only swing it if we're close
					if (IsUsingKnife())
					{
						const float knifeRange = (weapon && weapon->maxRange > 0.0f) ? weapon->maxRange + 11.0f : 75.0f;
						if (rangeToEnemy < knifeRange)
						{
							// since we've given ourselves away - run!
							ForceRun(5.0f);
							AttackWith(weapon, rangeToEnemy);
						}
					}
					else if (ShouldChargeWeapon(weapon, rangeToEnemy))
					{
						// hold the charge button: UpdateChargedFire() lets go when the shot is ready
						StartChargingWeapon(weapon);
						return;
					}
					else
					{
						AttackWith(weapon, rangeToEnemy);
					}
				}

				if (IsUsingPistol())
				{
					// high-skill bots fire their pistols quickly at close range
					if (GetProfile()->GetSkill() > 0.75f)
					{
						StartRapidFire();

						// fire as fast as possible
						m_fireWeaponTimestamp = 0.0f;
					}
					else
					{
						// fire somewhat quickly
						m_fireWeaponTimestamp = RANDOM_FLOAT(0.15f, 0.4f);
					}
				}
				else if (IsUsingKnife() || IsUsingGrenade() || IsUsingExplosive())
				{
					// these are paced by the weapon itself
					m_fireWeaponTimestamp = 0.0f;
				}
				// not using a pistol
				else
				{
					const float sprayRange = 400.0f;
					if (GetProfile()->GetSkill() < 0.5f || rangeToEnemy < sprayRange || IsUsingMachinegun())
					{
						// spray 'n pray if enemy is close, or we're not that good, or we're using an automatic weapon
						m_fireWeaponTimestamp = 0.0f;
					}
					else
					{
						const float distantTargetRange = 800.0f;
						if (!IsUsingSniperRifle() && rangeToEnemy > distantTargetRange)
						{
							// if very far away, fire slowly for better accuracy
							m_fireWeaponTimestamp = RANDOM_FLOAT(0.3f, 0.7f);
						}
						else
						{
							// fire short bursts for accuracy
							m_fireWeaponTimestamp = RANDOM_FLOAT(0.15f, 0.5f);
						}
					}
				}

				// subtract system latency
				m_fireWeaponTimestamp -= g_flBotFullThinkInterval;
				m_fireWeaponTimestamp += gpGlobals->time;
			}
		}
	}
}

// Is our view pointing at the given spot? Only the yaw is checked, as
// CSBot always did. halfSize is the half width of what we are aiming at.
bool CTsugiBot::IsAimOnTarget(const Vector &spot, float halfSize) const
{
	Vector2D toAimSpot = (spot - pev->origin).Make2D();
	float range = toAimSpot.NormalizeInPlace();

	const real_t degToRad = (M_PI / 180.0f);
	real_t yaw = pev->v_angle[YAW] * degToRad;

	Vector2D dir(Q_cos(yaw), Q_sin(yaw));
	real_t onTarget = DotProduct(toAimSpot, dir);

	// aiming tolerance depends on how close the target is - closer targets subtend larger angles
	real_t aimTolerance = Q_cos(Q_atan(halfSize / Q_max(range, 1.0f)));

	return onTarget > aimTolerance;
}

// ---------------------------------------------------------------------------
// Other fire modes. Weapons with a BotWeaponAltFire (glock rapid fire, MP5
// grenades, shotgun double barrel) switch to it when the range is right.
// ---------------------------------------------------------------------------

static float GetProjectileDrop(const BotWeaponInfo *weapon, float range);

bool CTsugiBot::ShouldUseAltFire(const BotWeaponInfo *weapon, float rangeToEnemy) const
{
	if (!weapon || !weapon->altFire.IsValid())
		return false;

	const BotWeaponAltFire &alt = weapon->altFire;
	if (rangeToEnemy < alt.minRange || rangeToEnemy > alt.maxRange)
		return false;

	const BotWeaponState *ws = GetWeaponState();
	if (!ws)
		return false;

	// not enough rounds in the clip (pressing it anyway starts a reload)
	if (alt.minClip > 0 && ws->activeId == weapon->id && ws->clip >= 0 && ws->clip < alt.minClip)
		return false;

	// nothing to launch
	if (alt.usesAmmo2)
	{
		if (weapon->ammo2 < 0 || weapon->ammo2 >= MAX_BOT_AMMO_SLOTS || ws->ammo[weapon->ammo2] <= 0)
			return false;
	}

	if (alt.projectileSpeed > 0.0f)
	{
		// launchers don't fire underwater
		if (pev->waterlevel == 3)
			return false;

		// only with a clear line to our enemy: a lob can't find them round a corner
		if (!IsEnemyVisible() || !m_enemy.IsValid())
			return false;

		// a low ceiling or a ledge on the way up would catch our own grenade
		if (alt.minRange > 0.0f)
		{
			const Vector src = GetEyePosition();
			Vector arc = CombatantCenter(m_enemy) - src;
			arc.z += GetProjectileDrop(weapon, rangeToEnemy);

			TraceResult result;
			UTIL_TraceLine(src, src + arc.Normalize() * alt.minRange, ignore_monsters, ignore_glass, ENT(pev), &result);
			if (result.flFraction < 1.0f)
				return false;
		}
	}

	return true;
}

void CTsugiBot::AttackWith(const BotWeaponInfo *weapon, float rangeToEnemy)
{
	if (ShouldUseAltFire(weapon, rangeToEnemy))
	{
		// the weapon fires the other mode whenever it's ready, and the primary
		// in between where the cooldowns allow it
		PressButtons(weapon->altFire.button);
	}

	PrimaryAttack();
}

float CTsugiBot::GetProjectileLift(const BotWeaponInfo *weapon, float rangeToEnemy) const
{
	if (!weapon || weapon->altFire.projectileSpeed <= 0.0f)
		return 0.0f;

	if (!ShouldUseAltFire(weapon, rangeToEnemy))
		return 0.0f;

	return GetProjectileDrop(weapon, rangeToEnemy);
}

// How far a lobbed alt fire projectile drops over the given range
static float GetProjectileDrop(const BotWeaponInfo *weapon, float range)
{
	float gravity = CVAR_GET_FLOAT("sv_gravity");
	if (gravity <= 0.0f)
		gravity = 800.0f;

	gravity *= weapon->altFire.projectileGravity;

	// how far it drops on the way (flat trajectory approximation)
	const float flightTime = range / weapon->altFire.projectileSpeed;
	return 0.5f * gravity * flightTime * flightTime;
}

// ---------------------------------------------------------------------------
// Charged fire. Weapons with a BotWeaponCharge (the HL gauss) fire a strong
// shot when their charge button is held and then let go. The bot holds the
// button until the weapon is fully charged and the enemy is in its sights,
// and never past the weapon's safe hold time.
// ---------------------------------------------------------------------------

// Charge this shot, or tap the primary fire?
bool CTsugiBot::ShouldChargeWeapon(const BotWeaponInfo *weapon, float rangeToEnemy) const
{
	if (!weapon || !weapon->charge.IsValid())
		return false;

	const BotWeaponCharge &charge = weapon->charge;

	// up close, quick shots: no time to charge, and the blast can hurt us
	if (rangeToEnemy < charge.minRange)
		return false;

	// charging underwater fizzles
	if (pev->waterlevel == 3)
		return false;

	// not enough ammo for a full charge: make what's left count
	int ammo = TheBotWeapons.GetTotalAmmo(m_index, weapon);
	if (ammo >= 0 && ammo < charge.minAmmo)
		return false;

	return true;
}

void CTsugiBot::StartChargingWeapon(const BotWeaponInfo *weapon)
{
	StopRapidFire();
	ClearPrimaryAttack();

	HoldButtons(weapon->charge.button);
	m_chargeStartTime = gpGlobals->time;
	m_chargeWeaponId = weapon->id;
	m_isChargeWallShot = false;

	PrintIfWatched("Charging %s\n", weapon->name);
}

void CTsugiBot::StopChargingWeapon()
{
	HoldButtons(0);
	m_chargeStartTime = 0.0f;
	m_chargeWeaponId = 0;
	m_isChargeWallShot = false;
	m_isVentingCharge = false;
	CancelGaussJump();
}

void CTsugiBot::ReleaseChargedWeapon()
{
	PrintIfWatched("Releasing charge after %3.1fs%s\n", gpGlobals->time - m_chargeStartTime, m_isChargeWallShot ? " (through the wall)" : "");

	StopChargingWeapon();

	// The weapon fires when no fire button is down. Keep them all up until it
	// has: a primary fire press now would fire a weak shot and waste the charge.
	BlockButtons(IN_ATTACK | IN_ATTACK2, 0.3f);

	m_fireWeaponTimestamp = gpGlobals->time + RANDOM_FLOAT(0.3f, 0.6f);
}

// Hold, aim and release a charging weapon. Invoked every Upkeep.
void CTsugiBot::UpdateChargedFire()
{
	m_isChargeWallShot = false;

	if (!IsChargingWeapon())
		return;

	// we switched weapons (holstering drops the charge) or died
	const BotWeaponInfo *weapon = GetActiveWeapon();
	if (!IsAlive() || !weapon || weapon->id != m_chargeWeaponId || !weapon->charge.IsValid())
	{
		StopChargingWeapon();
		return;
	}

	// out of ammo: the weapon fires the charge by itself. Underwater it fizzles.
	if (TheBotWeapons.GetTotalAmmo(m_index, weapon) == 0 || pev->waterlevel == 3)
	{
		StopChargingWeapon();
		return;
	}

	const BotWeaponCharge &charge = weapon->charge;
	const float held = gpGlobals->time - m_chargeStartTime;

	// never hold the charge long enough to hurt ourselves
	if (held >= charge.maxHoldTime)
	{
		// With nobody to shoot, a shot at whatever we happen to look at would
		// throw us backwards, off a ledge at worst. Fired straight up, the
		// kick only pushes us into the floor (GetKickJumpView()).
		const float ventTime = 0.5f;
		if (charge.kickSpeed > 0.0f && gpGlobals->deathmatch != 0.0f && !IsEnemyVisible() && held < charge.maxHoldTime + ventTime)
		{
			m_isVentingCharge = true;
			if (!IsKickJumpPending())
				KickJump();
			return;
		}

		ReleaseChargedWeapon();
		return;
	}

	// keep charging until full (with a little margin over the game's own timer)
	const float chargeMargin = 0.1f;
	if (held < charge.GetFullChargeTime() + chargeMargin)
		return;

	// fully charged: keep holding until there's someone to shoot
	edict_t *pEnemy = GetEnemy();
	if (!pEnemy || !IsCombatantAlive(pEnemy))
		return;

	Vector target;
	if (IsEnemyVisible())
	{
		target = m_aimSpot;
	}
	else
	{
		// they just ducked behind a wall: shoot through it if it's thin enough
		const float wallShotMemory = 2.5f;
		if (charge.maxWallThickness <= 0.0f || GetTimeSinceLastSawEnemy() > wallShotMemory)
			return;

		if (!CanShootThroughWall(CombatantCenter(pEnemy), charge.maxWallThickness))
			return;

		m_isChargeWallShot = true;
		target = CombatantCenter(pEnemy);
	}

	if (!IsAimOnTarget(target, HalfHumanWidth))
		return;

	if (IsFriendInLineOfFire())
		return;

	ReleaseChargedWeapon();
}

// Would a shot at the target go through a wall no thicker than maxThickness?
// Mirrors how the HL gauss punches through: a beam that hits the wall at a
// glancing angle bounces off instead, and it only gets through one wall.
bool CTsugiBot::CanShootThroughWall(const Vector &target, float maxThickness)
{
	const Vector src = GetEyePosition();
	Vector dir = target - src;
	if (dir.Length() < 1.0f)
		return false;

	dir = dir.Normalize();

	// where the beam goes in
	TraceResult entry;
	UTIL_TraceLine(src, target, ignore_monsters, ignore_glass, edict(), &entry);
	if (entry.flFraction >= 1.0f || entry.fStartSolid)
		return false;	// no wall in the way, or we are inside one

	// a glancing hit bounces off (more than 60 degrees from the wall's normal)
	if (-DotProduct(entry.vecPlaneNormal, dir) < 0.5f)
		return false;

	// where it comes out: the first surface seen from the target's side. With
	// more than one wall in the way this measures them all and the gap between,
	// so the shot is only taken when it really is a single thin wall.
	TraceResult exit;
	UTIL_TraceLine(target, entry.vecEndPos, ignore_monsters, ignore_glass, edict(), &exit);
	if (exit.fStartSolid || exit.flFraction >= 1.0f)
		return false;	// the target is inside the wall, or the traces disagree

	const float thickness = (exit.vecEndPos - entry.vecEndPos).Length();
	return thickness <= maxThickness;
}

// Set the current aim offset using given accuracy (1.0 = perfect aim, 0.0f = terrible aim)
void CTsugiBot::SetAimOffset(float accuracy)
{
	// if our accuracy is less than perfect, it will improve as we "focus in" while not rotating our view
	if (accuracy < 1.0f)
	{
		// if we moved our view, reset our "focus" mechanism
		if (IsViewMoving(100.0f))
			m_aimSpreadTimestamp = gpGlobals->time;

		// focusTime is the time it takes for a bot to "focus in" for very good aim, from 2 to 5 seconds
		const float focusTime = Q_max(5.0f * (1.0f - accuracy), 2.0f);

		float focusInterval = gpGlobals->time - m_aimSpreadTimestamp;
		float focusAccuracy = focusInterval / focusTime;

		// limit how much "focus" will help
		const float maxFocusAccuracy = 0.75f;

		if (focusAccuracy > maxFocusAccuracy)
			focusAccuracy = maxFocusAccuracy;

		accuracy = Q_max(accuracy, focusAccuracy);
	}

	PrintIfWatched("Accuracy = %4.3f\n", accuracy);

	// zooming in makes us more accurate
	float fov = (pev->fov > 0.0f) ? pev->fov : 90.0f;

	float range = (m_lastEnemyPosition - pev->origin).Length();
	const real_t maxOffset = range * (real_t(fov) / 90.0f) * 0.1;
	float error = maxOffset * (1 - accuracy);

	m_aimOffsetGoal[0] = RANDOM_FLOAT(-error, error);
	m_aimOffsetGoal[1] = RANDOM_FLOAT(-error, error);
	m_aimOffsetGoal[2] = RANDOM_FLOAT(-error, error);

	// define time when aim offset will automatically be updated
	m_aimOffsetTimestamp = gpGlobals->time + RANDOM_FLOAT(0.25f, 1.0f);
}

// Wiggle aim error based on GetProfile()->GetSkill()
void CTsugiBot::UpdateAimOffset()
{
	if (gpGlobals->time >= m_aimOffsetTimestamp)
		SetAimOffset(GetProfile()->GetSkill());

	// move current offset towards goal offset
	Vector d = m_aimOffsetGoal - m_aimOffset;
	const float stiffness = 0.1f;

	m_aimOffset.x += stiffness * d.x;
	m_aimOffset.y += stiffness * d.y;
	m_aimOffset.z += stiffness * d.z;
}

// Change our zoom level to be appropriate for the given range.
// Return true if the zoom level changed.
bool CTsugiBot::AdjustZoom(float range)
{
	bool adjustZoom = false;

	if (IsUsingSniperRifle())
	{
		// NOTE: This must be less than sniperMinRange in AttackState
		const float sniperZoomRange = 300.0f;

		// most HL scopes have a single zoom level: zoom in at range, out up close
		if (range <= sniperZoomRange)
		{
			if (GetZoomLevel() != NO_ZOOM)
				adjustZoom = true;
		}
		else
		{
			if (GetZoomLevel() == NO_ZOOM)
				adjustZoom = true;
		}
	}
	else
	{
		// zoom out
		if (GetZoomLevel() != NO_ZOOM)
			adjustZoom = true;
	}

	if (adjustZoom)
		SecondaryAttack();

	return adjustZoom;
}

// helpers to walk our inventory
template <typename Func>
static void ForEachOwnedWeapon(const CTsugiBot *me, Func func)
{
	for (int id = 1; id < 32; id++)
	{
		if (!BotWeaponDatabase::HasWeapon(me->edict(), id))
			continue;

		const BotWeaponInfo *info = TheBotWeapons.GetInfo(id);
		if (!info)
			continue;

		if (!func(info))
			break;
	}
}

static bool IsActiveWeaponClass(const CTsugiBot *me, WeaponClassType weaponClass)
{
	const BotWeaponInfo *info = me->GetActiveWeapon();
	return info && info->weaponClass == weaponClass;
}

bool CTsugiBot::IsUsingSniperRifle() const
{
	return IsActiveWeaponClass(this, WEAPONCLASS_SNIPER);
}

// Return true if we have a sniper rifle in our inventory
bool CTsugiBot::IsSniper() const
{
	bool found = false;
	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		if (info->weaponClass == WEAPONCLASS_SNIPER && HasWeaponAmmo(info))
		{
			found = true;
			return false;
		}
		return true;
	});

	return found;
}

// Return true if we are actively sniping (moving to sniper spot or settled in)
bool CTsugiBot::IsSniping() const
{
	if (GetTask() == MOVE_TO_SNIPER_SPOT || GetTask() == SNIPING)
		return true;

	return false;
}

bool CTsugiBot::IsUsingShotgun() const
{
	return IsActiveWeaponClass(this, WEAPONCLASS_SHOTGUN);
}

bool CTsugiBot::IsUsingMachinegun() const
{
	return IsActiveWeaponClass(this, WEAPONCLASS_AUTOMATIC);
}

bool CTsugiBot::IsUsingExplosive() const
{
	return IsActiveWeaponClass(this, WEAPONCLASS_EXPLOSIVE);
}

bool CTsugiBot::IsUsingKnife() const
{
	return IsActiveWeaponClass(this, WEAPONCLASS_MELEE);
}

bool CTsugiBot::IsUsingPistol() const
{
	return IsActiveWeaponClass(this, WEAPONCLASS_PISTOL);
}

bool CTsugiBot::IsUsingGrenade() const
{
	return IsActiveWeaponClass(this, WEAPONCLASS_GRENADE);
}

// Return true if we have no usable "primary" gun (shotgun, automatic, sniper or launcher) with ammo
bool CTsugiBot::IsPrimaryWeaponEmpty() const
{
	bool empty = true;
	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		switch (info->weaponClass)
		{
		case WEAPONCLASS_SHOTGUN:
		case WEAPONCLASS_AUTOMATIC:
		case WEAPONCLASS_SNIPER:
		case WEAPONCLASS_EXPLOSIVE:
			if (HasWeaponAmmo(info))
			{
				empty = false;
				return false;
			}
			break;
		default:
			break;
		}
		return true;
	});

	return empty;
}

// Return true if secondary weapon doesn't exist or is totally out of ammo
bool CTsugiBot::IsPistolEmpty() const
{
	bool empty = true;
	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		if (info->weaponClass == WEAPONCLASS_PISTOL && HasWeaponAmmo(info))
		{
			empty = false;
			return false;
		}
		return true;
	});

	return empty;
}

// Equip the given item
bool CTsugiBot::DoEquip(const BotWeaponInfo *pWeapon)
{
	if (!pWeapon)
		return false;

	// check if weapon has any ammo left
	if (!HasWeaponAmmo(pWeapon))
		return false;

	const BotWeaponInfo *active = GetActiveWeapon();
	if (active && active->id == pWeapon->id)
		return true;

	// equip it
	ClientCommand(pWeapon->name);
	m_equipTimer.Start();

	return true;
}

// Score a weapon for the current situation, -1 = don't use it
static int RateWeapon(const CTsugiBot *me, const BotWeaponInfo *info, float enemyRange)
{
	switch (info->weaponClass)
	{
	case WEAPONCLASS_NONE:
	case WEAPONCLASS_TRAP:
	case WEAPONCLASS_TOOL:
		return -1;
	default:
		break;
	}

	if (!me->HasWeaponAmmo(info))
		return -1;

	// can't fire underwater
	if (me->pev->waterlevel == 3 && !info->firesUnderwater)
		return -1;

	int score = info->priority;

	// grenades are a last resort when holding a weapon
	if (info->weaponClass == WEAPONCLASS_GRENADE)
		score = 1;

	// the bot's profile lists its favorite weapons, best first
	const BotProfile *profile = me->GetProfile();
	for (int i = 0; i < profile->GetWeaponPreferenceCount(); i++)
	{
		if (!Q_stricmp(profile->GetWeaponPreference(i), info->name))
		{
			score += 100 - 10 * i;
			break;
		}
	}

	if (enemyRange > 0.0f)
	{
		// splash damage up close would kill us
		if (info->minRange > 0.0f && enemyRange < info->minRange)
			return 0;

		// pointless out of range
		if (info->maxRange > 0.0f && enemyRange > info->maxRange)
			score /= 4;

		// prefer weapons that perform best at this distance
		if (info->idealRange > 0.0f)
		{
			float ratio = enemyRange / info->idealRange;
			if (ratio > 1.0f)
				ratio = 1.0f / ratio;

			score += int(20.0f * ratio);
		}
	}

	return score;
}

// Equip the best weapon we are carrying that has ammo
void CTsugiBot::EquipBestWeapon(bool mustEquip)
{
	// throttle how often equipping is allowed
	const float minEquipInterval = 5.0f;
	if (!mustEquip && m_equipTimer.HasStarted() && m_equipTimer.GetElapsedTime() < minEquipInterval)
		return;

	// switching weapons would throw our charge away
	if (!mustEquip && IsChargingWeapon())
		return;

	float enemyRange = -1.0f;
	if (m_enemy.IsValid())
		enemyRange = (m_enemy->v.origin - pev->origin).Length();

	const BotWeaponInfo *best = nullptr;
	int bestScore = 0;

	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		int score = RateWeapon(this, info, enemyRange);
		if (score > bestScore)
		{
			best = info;
			bestScore = score;
		}
		return true;
	});

	if (best)
		DoEquip(best);
}

// Equip our pistol
void CTsugiBot::EquipPistol()
{
	// throttle how often equipping is allowed
	const float minEquipInterval = 5.0f;
	if (m_equipTimer.HasStarted() && m_equipTimer.GetElapsedTime() < minEquipInterval)
		return;

	if (IsUsingPistol())
		return;

	const BotWeaponInfo *pistol = nullptr;
	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		if (info->weaponClass == WEAPONCLASS_PISTOL && HasWeaponAmmo(info))
		{
			if (!pistol || info->priority > pistol->priority)
				pistol = info;
		}
		return true;
	});

	DoEquip(pistol);
}

// Equip our melee weapon
void CTsugiBot::EquipKnife()
{
	if (IsUsingKnife())
		return;

	const BotWeaponInfo *melee = nullptr;
	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		if (info->weaponClass == WEAPONCLASS_MELEE)
		{
			melee = info;
			return false;
		}
		return true;
	});

	DoEquip(melee);
}

// Return true if we have a grenade in our inventory
bool CTsugiBot::HasGrenade() const
{
	bool found = false;
	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		if (info->weaponClass == WEAPONCLASS_GRENADE && HasWeaponAmmo(info))
		{
			found = true;
			return false;
		}
		return true;
	});

	return found;
}

// Equip a grenade, return false if we cant
bool CTsugiBot::EquipGrenade()
{
	// snipers don't use grenades
	if (IsSniper())
		return false;

	if (IsUsingGrenade())
		return true;

	const BotWeaponInfo *grenade = nullptr;
	ForEachOwnedWeapon(this, [&](const BotWeaponInfo *info) {
		if (info->weaponClass == WEAPONCLASS_GRENADE && HasWeaponAmmo(info))
		{
			grenade = info;
			return false;
		}
		return true;
	});

	return DoEquip(grenade);
}

// Reload our weapon if we must
void CTsugiBot::ReloadCheck()
{
	const float safeReloadWaitTime = 3.0f;
	const float reloadAmmoRatio = 0.6f;

	// don't bother to reload if there are no enemies left
	if (GetEnemiesRemaining() == 0)
		return;

	if (IsActiveWeaponReloading())
		return;

	const BotWeaponState *ws = GetWeaponState();
	const BotWeaponInfo *info = GetActiveWeapon();

	// weapons without a clip can't be reloaded
	if (!ws || !info || ws->clip < 0)
		return;

	// our last reload press never changed the clip: the game refused it (it thinks
	// the clip is full, or our ammo info is stale). Don't keep pressing reload every
	// couple of seconds, since every press makes us stand still waiting for it
	const float reloadRetryTime = 15.0f;
	if (m_reloadTimestamp > 0.0f && gpGlobals->time - m_reloadTimestamp < reloadRetryTime
		&& ws->lastClipChange < m_reloadTimestamp && !IsActiveWeaponClipEmpty())
		return;

	// nothing left to put in the clip
	if (info->ammo1 >= 0 && info->ammo1 < MAX_BOT_AMMO_SLOTS && ws->ammo[info->ammo1] <= 0)
		return;

	if (IsActiveWeaponClipEmpty())
	{
		// high-skill players switch to pistol instead of reloading during combat
		if (GetProfile()->GetSkill() > 0.5f && IsAttacking())
		{
			if (info->weaponClass != WEAPONCLASS_PISTOL && !IsPistolEmpty())
			{
				// switch to pistol instead of reloading
				EquipPistol();
				return;
			}
		}
	}
	else if (GetTimeSinceLastSawEnemy() > safeReloadWaitTime && GetActiveWeaponAmmoRatio() <= reloadAmmoRatio)
	{
		// high-skill players use all their ammo and switch to pistol instead of reloading during combat
		if (GetProfile()->GetSkill() > 0.5f && IsAttacking())
			return;
	}
	else
	{
		// do not need to reload
		return;
	}

	// don't reload the sniper rifle until it is totally out of ammo
	if (IsUsingSniperRifle() && !IsActiveWeaponClipEmpty())
		return;

	Reload();

	// move to cover to reload if there are enemies nearby
	if (GetNearbyEnemyCount())
	{
		// avoid enemies while reloading (above 0.75 skill always hide to reload)
		const float hideChance = 25.0f + 100.0f * GetProfile()->GetSkill();

		if (!IsHiding() && RANDOM_FLOAT(0.0f, 100.0f) < hideChance)
		{
			const float safeTime = 5.0f;
			if (GetTimeSinceLastSawEnemy() < safeTime)
			{
				PrintIfWatched("Retreating to a safe spot to reload!\n");
				const Vector *spot = FindNearbyRetreatSpot(this, 1000.0f);
				if (spot)
				{
					// ignore enemies for a second to give us time to hide
					// reaching our hiding spot clears our disposition
					IgnoreEnemies(10.0f);

					Run();
					StandUp();
					Hide(spot, 0.0f);
				}
			}
		}
	}
}

// Return true if a friend is in our weapon's way
// TODO: Check more rays for safety.
// Does the ray from 'start' along the unit vector 'dir' pass through the box?
static bool RayHitsBox(const Vector &start, const Vector &dir, const Vector &mins, const Vector &maxs)
{
	float tNear = 0.0f, tFar = 1.0e9f;

	for (int i = 0; i < 3; i++)
	{
		if (Q_abs(dir[i]) < 1.0e-6f)
		{
			// parallel to this pair of faces: inside them or never
			if (start[i] < mins[i] || start[i] > maxs[i])
				return false;
			continue;
		}

		float t1 = (mins[i] - start[i]) / dir[i];
		float t2 = (maxs[i] - start[i]) / dir[i];
		if (t1 > t2)
		{
			float t = t1;
			t1 = t2;
			t2 = t;
		}

		tNear = Q_max(tNear, t1);
		tFar = Q_min(tFar, t2);
		if (tNear > tFar)
			return false;
	}

	return true;
}

bool CTsugiBot::IsFriendInLineOfFire()
{
	UTIL_MakeVectors(pev->punchangle + pev->v_angle);

	// compute the unit vector along our view
	Vector aimDir = gpGlobals->v_forward;
	Vector target = GetEyePosition();

	// trace the bullet's path
	TraceResult result;
	UTIL_TraceLine(GetEyePosition(), target + 10000.0f * aimDir, dont_ignore_monsters, ignore_glass, edict(), &result);

	// don't shoot the scientist standing in front of the alien, nor the one
	// just behind it: misses and spread fly on past the target
	if (result.pHit && IsMonsterEdict(result.pHit) && Monster_GetDisposition(result.pHit, edict(), false) == MONSTER_FRIENDLY)
		return true;

	for (int i = 0; i < Monsters_Count(); i++)
	{
		edict_t *pMonster = Monsters_Get(i);

		Vector mins, maxs;
		MonsterBodyBounds(pMonster, &mins, &maxs);

		float along = DotProduct((mins + maxs) * 0.5f - target, aimDir);
		if (along <= 0.0f)
			continue;

		// closer than the first wall along our aim
		if (along > (result.vecEndPos - target).Length() + 64.0f && !IsMonsterEdict(result.pHit))
			continue;

		// does our aim pass through its whole body, with room for spread that
		// grows with the distance? (A distance from its center alone misses
		// the head and feet of anything taller than it is wide.)
		float margin = 8.0f + 0.05f * along;
		Vector pad(margin, margin, margin);
		if (!RayHitsBox(target, aimDir, mins - pad, maxs + pad))
			continue;

		if (Monster_GetDisposition(pMonster, edict(), false) == MONSTER_FRIENDLY)
			return true;
	}

	// in free for all there are no friends
	if (GetTeam() == 0)
		return false;

	if (result.pHit && (result.pHit->v.flags & FL_CLIENT) && IsPlayerAlive(result.pHit))
	{
		if (BotRelationship(result.pHit) == BOT_TEAMMATE)
			return true;
	}

	return false;
}

// Return line-of-sight distance to obstacle along weapon fire ray
float CTsugiBot::ComputeWeaponSightRange()
{
	UTIL_MakeVectors(pev->punchangle + pev->v_angle);

	// compute the unit vector along our view
	Vector aimDir = gpGlobals->v_forward;
	Vector target = GetEyePosition();

	// trace the bullet's path
	TraceResult result;
	UTIL_TraceLine(GetEyePosition(), target + 10000.0f * aimDir, dont_ignore_monsters, ignore_glass, edict(), &result);

	return (GetEyePosition() - result.vecEndPos).Length();
}
