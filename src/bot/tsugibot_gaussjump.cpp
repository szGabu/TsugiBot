// tsugibot_gaussjump.cpp - bots that hunt with a gauss in hand use its kick to
// cover long open stretches of their path.
//
// In multiplayer, a charged gauss shot pushes the shooter back:
// CGauss::StartFire() takes forward * damage * 5 off the player's velocity.
// The bot charges on the run, turns its view back and down for the single
// command that fires, and flies on along its path. The shot goes off after
// that command's movement, so it adds to the running speed as it is.
//
// The arc is simulated twice. Before charging, from where the bot will be once
// the charge is ready, so uranium isn't spent where there's no room to jump.
// And again from its real position, speed and charge right before firing. If
// the jump isn't safe by then, the bot keeps the charge for the next enemy.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/game_kind.h"

// Launch up at this speed at most: it is also the speed we land with on level
// ground, and falls hurt above 580 (PLAYER_MAX_SAFE_FALL_SPEED).
static const float GaussJumpUpSpeed = 480.0f;
static const float GaussJumpMaxFallSpeed = 560.0f;

// How far down the view points for the shot. The beam bounces off surfaces it
// hits at less than 30 degrees, with a blast that would hurt us: never go
// that flat. Steeper than needed only wastes speed.
static const float GaussJumpPitch = 35.0f;
static const float GaussJumpMinPitch = 31.0f;
static const float GaussJumpMinHitCos = 0.505f;

// The weapon only fires a charge once it has spun up, 0.5s after it started
static const float GaussJumpMinCharge = 0.6f;

// Limits on what we spend and risk. A jump takes 3 to 9 uranium, and this
// leaves a good full charge for the next fight.
static const int GaussJumpMinAmmo = 40;
static const float GaussJumpMinHealth = 50.0f;

// Some mods took the kick out of their gauss: stop trying after a few shots
// that didn't move us. The mod can't change while we are loaded.
static const int GaussJumpMaxMisfires = 3;
static int s_gaussJumpMisfires = 0;

// Do we hold a weapon that can throw us, and can we afford it
bool CTsugiBot::CanGaussJump() const
{
	if (cv_bot_gaussjump.value <= 0.0f || !TheGameKind().useGaussJump || s_gaussJumpMisfires >= GaussJumpMaxMisfires)
		return false;

	// the game only kicks the shooter off the ground in multiplayer
	const BotWeaponInfo *weapon = GetActiveWeapon();
	if (gpGlobals->deathmatch == 0.0f || !weapon || !weapon->charge.IsValid() || weapon->charge.kickSpeed <= 0.0f)
		return false;

	return pev->health >= GaussJumpMinHealth;
}

// The launch that sends us along 'dir' when we fire after charging for 'held'
// seconds while moving at 'velocity'.
bool CTsugiBot::ComputeGaussLaunch(float held, const Vector2D &velocity, const Vector2D &dir, Vector *launch, Vector *viewAngles) const
{
	const BotWeaponInfo *weapon = GetActiveWeapon();
	if (!weapon)
		return false;

	const float kick = weapon->charge.kickSpeed * Q_min(held / weapon->charge.GetFullChargeTime(), 1.0f);

	float pitch = GaussJumpPitch;
	if (kick * Q_sin(Q_deg2rad(pitch)) > GaussJumpUpSpeed)
		pitch = Q_max(Q_rad2deg(asinf(GaussJumpUpSpeed / kick)), GaussJumpMinPitch);

	const float forwardKick = kick * Q_cos(Q_deg2rad(pitch));
	const float upKick = kick * Q_sin(Q_deg2rad(pitch));

	// the movement code only lets go of the ground above 180
	const float minUpSpeed = 200.0f;
	if (upKick < minUpSpeed)
		return false;

	// kick against any sideways speed, so the sum goes straight along 'dir'
	const Vector2D side(-dir.y, dir.x);
	const float sideSpeed = DotProduct(velocity, side);
	if (Q_abs(sideSpeed) > 0.5f * forwardKick)
		return false;

	const float alongKick = Q_sqrt(forwardKick * forwardKick - sideSpeed * sideSpeed);
	const Vector2D kickDir = dir * alongKick - side * sideSpeed;

	const float speed = DotProduct(velocity, dir) + alongKick;
	*launch = Vector(dir.x * speed, dir.y * speed, upKick);

	// the kick goes against the view
	*viewAngles = Vector(pitch, UTIL_VecToYaw(Vector(-kickDir.x, -kickDir.y, 0.0f)), 0.0f);
	return true;
}

// Fire from 'origin' at the given angles: does the beam go into the floor,
// steep enough not to bounce, and hit nobody?
bool CTsugiBot::IsGaussLaunchShotClear(const Vector &origin, const Vector &viewAngles) const
{
	UTIL_MakeVectors(viewAngles);
	const Vector dir = gpGlobals->v_forward;
	const Vector src = origin + pev->view_ofs;

	const float range = 300.0f;
	TraceResult result;
	UTIL_TraceLine(src, src + dir * range, dont_ignore_monsters, ENT(pev), &result);

	if (result.flFraction >= 1.0f || result.fStartSolid || !result.pHit)
		return false;

	if (result.pHit->v.takedamage != DAMAGE_NO)
		return false;

	return -DotProduct(result.vecPlaneNormal, dir) >= GaussJumpMinHitCos;
}

// Could we jump down our path when we are 'lead' units further along it, with
// 'held' seconds of charge? Checks everything but our own state.
bool CTsugiBot::FindGaussLaunch(float held, float lead, Vector *viewAngles, int *landingIndex) const
{
	const float gravity = GetJumpGravity();
	if (gravity <= 0.0f)
		return false;

	Vector start = pev->origin;
	const float runSpeed = pev->velocity.Length2D();

	if (lead > 0.0f)
	{
		if (!GetPathSpotAhead(lead, 0.0f, &start))
			return false;

		// clear of the floor on slopes
		start.z += HalfHumanHeight + 2.0f;
	}

	// how far does it take us, if we run straight at the landing
	Vector launch;
	const Vector2D ahead(1.0f, 0.0f);
	if (!ComputeGaussLaunch(held, ahead * runSpeed, ahead, &launch, viewAngles))
		return false;

	const float range = launch.x * 2.0f * launch.z / gravity;

	// ground friction (4 per second) takes the extra speed off after landing
	const float frictionSlide = Q_max(launch.x - runSpeed, 0.0f) / 4.0f;
	const float slideRange = 1.3f * frictionSlide + 32.0f;

	// The charge keeps growing while we wait for the right moment, and the
	// jump with it: plan with room to spare.
	const float planMargin = 150.0f;
	const float endMargin = (lead > 0.0f) ? slideRange + planMargin : slideRange;

	Vector aim;
	if (!GetPathSpotAhead(lead + range, endMargin, &aim))
		return false;

	// only down a straight stretch of path: around a bend we'd come out ahead
	// of nothing
	Vector2D dir = (aim - start).Make2D();
	const float straight = dir.NormalizeInPlace();
	if (straight < 0.95f * range)
		return false;

	// and not fresh out of a turn, still running sideways
	const float turnRange = 100.0f;
	Vector before;
	if (lead > turnRange)
	{
		if (!GetPathSpotAhead(lead - turnRange, 0.0f, &before))
			return false;

		Vector2D heading = (start - before).Make2D();
		heading.NormalizeInPlace();
		const float maxTurnCos = 0.9f;
		if (DotProduct(heading, dir) < maxTurnCos)
			return false;
	}

	// from here, with the speed we really have; from further along, assume we
	// run straight
	const Vector2D velocity = (lead > 0.0f) ? dir * runSpeed : pev->velocity.Make2D();

	// we must already head that way: against our run the kick goes to waste
	const float maxHeadingCos = 0.8f;
	if (DotProduct(velocity, dir) < maxHeadingCos * runSpeed)
		return false;

	if (!ComputeGaussLaunch(held, velocity, dir, &launch, viewAngles))
		return false;

	if (!IsGaussLaunchShotClear(start, *viewAngles))
		return false;

	Vector landing;
	if (!CheckJumpArc(start, launch, GaussJumpMaxFallSpeed, slideRange, &landing))
		return false;

	// We still move a little within the command that fires. A jump that only
	// just clears a corner now might not from there.
	const float clearance = 6.0f;
	const Vector side(-dir.y * clearance, dir.x * clearance, 0.0f);
	Vector sideLanding;
	if (!CheckJumpArc(start + side, launch, GaussJumpMaxFallSpeed, slideRange, &sideLanding)
		|| !CheckJumpArc(start - side, launch, GaussJumpMaxFallSpeed, slideRange, &sideLanding))
		return false;

	*landingIndex = FindPathLanding(landing);
	return *landingIndex >= 0;
}

// Are we charging for a jump that is about to start? A charge that is ready
// for longer than this missed its chance: it may get another one further on,
// but other ways to move faster don't have to wait for it.
bool CTsugiBot::IsAboutToGaussJump() const
{
	const float patience = 0.5f;
	return m_isGaussJumpCharging && IsHunting() && gpGlobals->time - m_chargeStartTime < m_gaussJumpChargeTime + patience;
}

// Everything the launch needs right now. Asked again for the command that fires.
bool CTsugiBot::GetKickJumpView(Vector *viewAngles)
{
	if (m_isVentingCharge)
	{
		// only standing on the ground: in the air it would slam us down
		if (!IsChargingWeapon() || IsEnemyVisible() || !(pev->flags & FL_ONGROUND) || IsOnLadder())
			return false;

		*viewAngles = Vector(-89.0f, pev->v_angle.y, 0.0f);
		return true;
	}

	const float minSpeed = 150.0f;
	if (!m_isGaussJumpCharging || !IsChargingWeapon() || !IsHunting() || !HasPath() || !CanGaussJump() || !CanLeaveGround(minSpeed))
		return false;

	// an enemy showed up: the charge is for them
	if (IsAttacking() || IsEnemyVisible())
		return false;

	// the shot goes where the view and the recoil of getting hit add up to
	if (pev->punchangle.Length() > 1.0f)
		return false;

	const float held = gpGlobals->time - m_chargeStartTime;
	if (held < GaussJumpMinCharge)
		return false;

	int landingIndex;
	if (!FindGaussLaunch(held, 0.0f, viewAngles, &landingIndex))
		return false;

	m_longJumpPathIndex = landingIndex;
	m_longJumpPathArea = m_path[landingIndex].area;
	return true;
}

// The charged shot went off
void CTsugiBot::OnKickJumpFired(bool launched)
{
	const bool vented = m_isVentingCharge;
	StopChargingWeapon();

	// see ReleaseChargedWeapon()
	const float recoverTime = 0.3f;
	BlockButtons(IN_ATTACK | IN_ATTACK2, recoverTime);
	m_fireWeaponTimestamp = gpGlobals->time + recoverTime;

	m_nextGaussJumpTimestamp = gpGlobals->time + RANDOM_FLOAT(4.0f, 8.0f);

	if (vented)
	{
		PrintIfWatched("Nobody to shoot: letting my charge go\n");
		return;
	}

	if (!launched)
	{
		s_gaussJumpMisfires++;
		m_longJumpPathIndex = -1;
		m_longJumpPathArea = nullptr;
		PrintIfWatched("My gauss didn't kick me off the ground\n");
		return;
	}

	s_gaussJumpMisfires = 0;
	OnLongJumpStarted();
	PrintIfWatched("Gauss jumping down my path\n");
}

// Stop planning to jump. A charge in progress is kept for the next enemy.
void CTsugiBot::CancelGaussJump()
{
	m_isGaussJumpCharging = false;
}

// While hunting: charge up for a jump when there's room for one ahead, and
// jump once the charge is ready. Invoked every Update.
void CTsugiBot::UpdateGaussJump()
{
	if (m_isGaussJumpCharging)
	{
		const float held = gpGlobals->time - m_chargeStartTime;
		const float spinUpTime = 0.25f;

		// The game takes one uranium the moment the charge starts. If it hasn't,
		// the weapon wasn't ready yet and we don't know how strong the shot is.
		bool started = held < spinUpTime || TheBotWeapons.GetTotalAmmo(m_index, GetActiveWeapon()) < m_gaussJumpAmmo;

		if (!CanGaussJump() || !started)
		{
			CancelGaussJump();
			m_nextGaussJumpTimestamp = gpGlobals->time + RANDOM_FLOAT(4.0f, 8.0f);
			return;
		}

		Vector viewAngles;
		if (held >= m_gaussJumpChargeTime && !IsKickJumpPending() && GetKickJumpView(&viewAngles))
			KickJump();

		return;
	}

	const float minSpeed = 150.0f;
	if (gpGlobals->time < m_nextGaussJumpTimestamp || IsChargingWeapon() || !HasPath() || !CanGaussJump() || !CanLeaveGround(minSpeed))
		return;

	// don't look for a place to jump all the time
	m_nextGaussJumpTimestamp = gpGlobals->time + RANDOM_FLOAT(0.4f, 0.6f);

	const BotWeaponInfo *weapon = GetActiveWeapon();
	const int ammo = TheBotWeapons.GetTotalAmmo(m_index, weapon);
	if (ammo < GaussJumpMinAmmo)
		return;

	// not in the middle of trouble, nor right after drawing or firing the gun
	const float safeTime = 3.0f;
	const float drawTime = 1.0f;
	if (IsEnemyVisible() || GetTimeSinceLastSawEnemy() < safeTime || GetTimeSinceAttacked() < safeTime)
		return;

	if (m_equipTimer.HasStarted() && m_equipTimer.GetElapsedTime() < drawTime)
		return;

	if (gpGlobals->time < m_fireWeaponTimestamp + drawTime)
		return;

	// the longest jump there is room for
	static const float chargeParts[] = { 0.8f, 0.67f, 0.54f, 0.42f };
	const float runSpeed = pev->velocity.Length2D();

	for (float part : chargeParts)
	{
		const float held = Q_max(part * weapon->charge.GetFullChargeTime(), GaussJumpMinCharge);

		Vector viewAngles;
		int landingIndex;
		if (!FindGaussLaunch(held, runSpeed * held, &viewAngles, &landingIndex))
			continue;

		StartChargingWeapon(weapon);
		m_isGaussJumpCharging = true;
		m_gaussJumpChargeTime = held;
		m_gaussJumpAmmo = ammo;
		return;
	}
}
