// tsugibot_longjump.cpp - bots that carry the long jump module use it all the
// time: to cover ground faster along their path, and in combat, where they
// long jump from side to side towards their target to be hard to hit.
//
// Every jump is simulated first with hull traces along the arc the game will
// give it: a jump that would hit a wall or a ceiling, land off the nav mesh,
// in lava or slime, hard enough to hurt, or slide off a ledge after landing,
// is never started.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/game_kind.h"

// pm_shared.c PM_Jump: the launch velocity of a long jump
static const float LongJumpSpeed = 350.0f * 1.6f;		// PLAYER_LONGJUMP_SPEED * 1.6, along the view
static const float LongJumpUpSpeed = 299.33f;			// sqrt(2 * 800 * 56)

// Fall damage starts above PLAYER_MAX_SAFE_FALL_SPEED (580): stay well under
static const float LongJumpMaxFallSpeed = 500.0f;

// Keep landings this far from walls ahead: air control and frame timing can
// stretch a jump a little.
static const float LongJumpWallMargin = 32.0f;

// After landing the player slides a while before friction brings the long
// jump speed back down to running speed: the ground must hold that far.
static const float LongJumpSlideRange = 200.0f;

// The game sets the "slj" physics key to "1" on players that picked up the
// long jump module and reads it back in PM_Jump, the same way in every mod
// built on the HL player movement code. Reading it keeps this mod agnostic.
bool CTsugiBot::HasLongJump() const
{
	if (!g_engfuncs.pfnGetPhysicsKeyValue)
		return false;

	const char *slj = g_engfuncs.pfnGetPhysicsKeyValue(edict(), "slj");
	return slj && Q_atoi(slj) == 1;
}

// Is the bot in the air because of a long jump
bool CTsugiBot::IsLongJumping()
{
	const float maxAirTime = 2.0f;
	if (gpGlobals->time - GetLongJumpTimestamp() > maxAirTime)
		return false;

	return IsJumping();
}

void CTsugiBot::OnLongJumpStarted()
{
	// the jump puts us further down our path than the path follower looks
	// (if it is still the path the jump was checked against)
	if (m_longJumpPathIndex > 0 && m_longJumpPathIndex < m_pathLength && m_path[m_longJumpPathIndex].area == m_longJumpPathArea)
		SetPathIndex(m_longJumpPathIndex);

	m_longJumpPathIndex = -1;
	m_longJumpPathArea = nullptr;
}

bool CTsugiBot::IsLongJumpSafe(float yaw) const
{
	Vector landing;
	return CheckLongJump(yaw, &landing);
}

// Running freely on the ground, with nothing that a big jump would interrupt
bool CTsugiBot::CanLeaveGround(float minSpeed)
{
	if (IsLongJumpPending())
		return false;

	if (!IsAlive() || !(pev->flags & FL_ONGROUND) || (pev->flags & FL_DUCKING) || IsCrouching())
		return false;

	if (pev->waterlevel >= 2 || IsOnLadder() || IsUsingLadder() || IsJumping() || m_isJumpCrouching)
		return false;

	return !pev->velocity.Make2D().IsLengthLessThan(minSpeed);
}

// Everything a long jump needs, other than a place to land
bool CTsugiBot::CanStartLongJump(float minSpeed)
{
	if (cv_bot_longjump.value <= 0.0f || !TheGameKind().useLongJump)
		return false;

	if (gpGlobals->time < m_nextLongJumpTimestamp || !CanLeaveGround(minSpeed))
		return false;

	return HasLongJump();
}

// BotCOS/BotSIN come from a coarse table: a jump needs the exact direction
static Vector2D YawToDir(float yaw)
{
	float rad = yaw * (M_PI / 180.0f);
	return Vector2D(cosf(rad), sinf(rad));
}

static bool IsHurtfulContents(int contents)
{
	return contents == CONTENTS_LAVA || contents == CONTENTS_SLIME || contents == CONTENTS_SKY;
}

// The gravity that pulls us down in a jump
float CTsugiBot::GetJumpGravity() const
{
	float gravity = CVAR_GET_FLOAT("sv_gravity");
	if (pev->gravity > 0.0f)
		gravity *= pev->gravity;

	return gravity;
}

// Simulate a long jump along 'yaw' from where we stand. Returns true if it is
// safe, with the spot (hull origin) where it lands.
bool CTsugiBot::CheckLongJump(float yaw, Vector *landing) const
{
	const Vector2D dir = YawToDir(yaw);
	const Vector velocity(LongJumpSpeed * dir.x, LongJumpSpeed * dir.y, LongJumpUpSpeed);

	return CheckJumpArc(pev->origin, velocity, LongJumpMaxFallSpeed, LongJumpSlideRange, landing);
}

// Simulate a jump that leaves 'start' (hull origin) at 'velocity'. It must not
// land faster than 'maxFallSpeed', and needs ground to slide 'slideRange' on.
bool CTsugiBot::CheckJumpArc(const Vector &start, const Vector &velocity, float maxFallSpeed, float slideRange, Vector *landing) const
{
	const float gravity = GetJumpGravity();
	if (gravity <= 0.0f)
		return false;

	Vector2D dir = velocity.Make2D();
	dir.NormalizeInPlace();

	// Follow the arc with the standing hull (duck is let go right after the
	// launch). Anything but a floor in the way means a crash.
	const float timeStep = 0.075f;
	const float maxTime = 1.5f;
	const float maxDrop = (maxFallSpeed * maxFallSpeed - velocity.z * velocity.z) / (2.0f * gravity);

	Vector from = start;
	bool landed = false;
	TraceResult result;

	for (float t = timeStep; t <= maxTime; t += timeStep)
	{
		Vector to = start + velocity * t;
		to.z -= 0.5f * gravity * t * t;

		UTIL_TraceHull(from, to, ignore_monsters, human_hull, ENT(pev), &result);

		if (result.fStartSolid || result.fAllSolid)
			return false;

		if (result.flFraction < 1.0f)
		{
			// only landing on walkable ground ends the jump well
			if (result.vecPlaneNormal.z < 0.7f)
				return false;

			*landing = result.vecEndPos;
			landed = true;
			break;
		}

		// falling deeper than we can land from without getting hurt
		if (to.z < start.z - maxDrop)
			return false;

		from = to;
	}

	if (!landed)
		return false;

	if (start.z - landing->z > maxDrop)
		return false;

	Vector feet = *landing;
	feet.z -= HalfHumanHeight - 1.0f;

	if (IsHurtfulContents(POINT_CONTENTS(feet)))
		return false;

	// land where bots can walk on: on the nav mesh, at the height it has there
	CNavArea *area = TheNavAreaGrid.GetNavArea(landing);
	if (!area)
		return false;

	const float tolerance = 24.0f;
	if (Q_abs(area->GetZ(landing) - (landing->z - HalfHumanHeight)) > tolerance)
		return false;

	// the slide after landing must not carry us over a ledge
	Vector slideDir(dir.x, dir.y, 0.0f);
	Vector slideFrom = *landing + Vector(0, 0, StepHeight);

	const float slideStep = 34.0f;
	const int slideChecks = Q_max(int(ceilf(slideRange / slideStep)), 1);
	for (int i = 1; i <= slideChecks; i++)
	{
		Vector slideTo = slideFrom + slideDir * (slideRange / slideChecks);

		UTIL_TraceHull(slideFrom, slideTo, ignore_monsters, human_hull, ENT(pev), &result);
		if (result.fStartSolid)
			break;

		// A wall stops the slide, that's fine, unless it is right where we
		// land: we would smash into it before touching down.
		bool blocked = result.flFraction < 1.0f;
		if (blocked && (result.vecEndPos - *landing).Length2D() < LongJumpWallMargin)
			return false;

		slideTo = result.vecEndPos;

		// the ground under where the slide got to
		UTIL_TraceLine(slideTo, slideTo - Vector(0, 0, HalfHumanHeight + StepHeight + maxDrop), ignore_monsters, ENT(pev), &result);
		if (result.flFraction >= 1.0f)
			return false;

		if (IsHurtfulContents(POINT_CONTENTS(result.vecEndPos + Vector(0, 0, 1))))
			return false;

		// a drop we wouldn't take walking off a ledge either
		if (landing->z - HalfHumanHeight - result.vecEndPos.z > JumpCrouchHeight)
			return false;

		if (blocked)
			break;

		slideFrom = slideTo;
	}

	return true;
}

// The spot on the ground 'distance' further down our path. Fails if the path
// ends less than 'endMargin' past it, or has ladders, crouching or its own
// jumps on the way: those are left to the path follower.
bool CTsugiBot::GetPathSpotAhead(float distance, float endMargin, Vector *spot) const
{
	if (!HasPath() || m_pathIndex < 1 || m_pathIndex >= m_pathLength)
		return false;

	float along = 0.0f;
	bool found = false;
	Vector from(pev->origin.x, pev->origin.y, pev->origin.z - HalfHumanHeight);

	for (int i = m_pathIndex; i < m_pathLength; i++)
	{
		if (m_path[i].ladder || (m_path[i].area->GetAttributes() & (NAV_JUMP | NAV_CROUCH)))
			return false;

		const Vector &to = m_path[i].pos;
		const float length = (to - from).Length2D();

		if (!found && along + length >= distance)
		{
			const float t = (length > 0.0f) ? (distance - along) / length : 0.0f;
			*spot = from + t * (to - from);
			found = true;
		}

		along += length;
		from = to;

		if (found && along >= distance + endMargin)
			return true;
	}

	// too close to the end of the path: we'd overshoot it
	return false;
}

// Which part of our path, ahead of us, does a jump that lands here (hull
// origin) come down on? -1 if it misses the path.
int CTsugiBot::FindPathLanding(const Vector &landing) const
{
	const float maxPathDistance = 48.0f;
	int landingIndex = -1;
	float bestDistSq = maxPathDistance * maxPathDistance;
	const Vector landingFeet(landing.x, landing.y, landing.z - HalfHumanHeight);

	for (int i = m_pathIndex; i < m_pathLength; i++)
	{
		const Vector &a = m_path[i - 1].pos;
		const Vector &b = m_path[i].pos;

		Vector seg = b - a;
		float segLengthSq = seg.LengthSquared();
		float t = (segLengthSq > 0.0f) ? DotProduct(landingFeet - a, seg) / segLengthSq : 0.0f;
		t = Q_max(0.0f, Q_min(1.0f, t));

		Vector close = a + t * seg;
		if (Q_abs(close.z - landingFeet.z) > JumpCrouchHeight)
			continue;

		float distSq = (close - landingFeet).Make2D().LengthSquared();
		if (distSq < bestDistSq)
		{
			bestDistSq = distSq;
			landingIndex = i;
		}
	}

	return landingIndex;
}

// While following a path: long jump down long straight stretches of it, when
// the jump lands back on the path.
bool CTsugiBot::TryPathLongJump()
{
	const float minSpeed = 150.0f;
	if (gpGlobals->time < m_nextLongJumpCheckTimestamp || !CanStartLongJump(minSpeed))
		return false;

	// a bot that can't long jump here is likely to be unable to a moment later
	m_nextLongJumpCheckTimestamp = gpGlobals->time + RANDOM_FLOAT(0.2f, 0.4f);

	// charging for a gauss jump: it would start from somewhere else
	if (IsAboutToGaussJump())
		return false;

	// aim at the spot of the path one jump length away
	const float jumpRange = 420.0f;
	const float endMargin = 100.0f;

	Vector aim;
	if (!GetPathSpotAhead(jumpRange, endMargin, &aim))
		return false;

	const float yaw = UTIL_VecToYaw(aim - pev->origin);

	// don't jump sideways out of a turn: we must already head that way
	Vector2D heading = pev->velocity.Make2D();
	heading.NormalizeInPlace();
	Vector2D jumpDir = YawToDir(yaw);
	const float maxHeadingAngleCos = 0.7f;	// 45 degrees
	if (DotProduct(heading, jumpDir) < maxHeadingAngleCos)
		return false;

	Vector landing;
	if (!CheckLongJump(yaw, &landing))
		return false;

	// it must land back on the path, ahead of us
	const int landingIndex = FindPathLanding(landing);
	if (landingIndex < 0)
		return false;

	m_longJumpPathIndex = landingIndex;
	m_longJumpPathArea = m_path[landingIndex].area;
	LongJump(yaw);

	m_nextLongJumpTimestamp = gpGlobals->time + RANDOM_FLOAT(1.0f, 1.5f);
	PrintIfWatched("Long jumping down my path\n");
	return true;
}

// In combat: long jump from side to side towards the enemy, to dodge
// projectiles and close in. Up close, jump across it instead of into it.
bool CTsugiBot::TryCombatLongJump(edict_t *pEnemy)
{
	const float minSpeed = 60.0f;
	if (!pEnemy || gpGlobals->time < m_nextLongJumpCheckTimestamp || !CanStartLongJump(minSpeed))
		return false;

	if (IsUsingScope())
		return false;

	Vector toEnemy = pEnemy->v.origin - pev->origin;
	float range = toEnemy.Length2D();
	float enemyYaw = UTIL_VecToYaw(toEnemy);

	// how far off the line to the enemy to jump
	float minAngle, maxAngle;
	if (range > 400.0f)
	{
		minAngle = 25.0f;
		maxAngle = 55.0f;
	}
	else if (range > 200.0f)
	{
		minAngle = 55.0f;
		maxAngle = 85.0f;
	}
	else
	{
		minAngle = 80.0f;
		maxAngle = 110.0f;
	}

	float angle = RANDOM_FLOAT(minAngle, maxAngle);
	const float widerAngle = 25.0f;

	// the side we jump to alternates; try the other one if it is blocked
	const float tries[] =
	{
		angle * m_longJumpSide,
		(angle + widerAngle) * m_longJumpSide,
		-angle * m_longJumpSide,
		-(angle + widerAngle) * m_longJumpSide,
	};

	for (float offset : tries)
	{
		float yaw = NormalizeAngle(enemyYaw + offset);

		Vector landing;
		if (!CheckLongJump(yaw, &landing))
			continue;

		m_longJumpPathIndex = -1;
		LongJump(yaw);

		// next time the other side, now and then the same one again
		const float sameSideChance = 20.0f;
		int side = (offset > 0.0f) ? 1 : -1;
		m_longJumpSide = (RANDOM_FLOAT(0.0f, 100.0f) < sameSideChance) ? side : -side;

		// frenetic: jump again shortly after landing
		m_nextLongJumpTimestamp = gpGlobals->time + RANDOM_FLOAT(0.9f, 1.2f);
		PrintIfWatched("Long jumping at my enemy\n");
		return true;
	}

	// nowhere to jump from here: wait until we moved a bit
	m_nextLongJumpCheckTimestamp = gpGlobals->time + 0.2f;
	return false;
}
