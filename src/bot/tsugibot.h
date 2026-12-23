// tsugibot.h - CTsugiBot, the bot AI.
//
// Port of CCSBot (ReGameDLL_CS dlls/bot/cs_bot.h) with everything tied to
// Counter-Strike removed: no bomb, hostages, VIP, buying, radio/chatter,
// round "safe time", shields or CS weapon specifics. What's left is the
// generic brain: nav mesh pathfinding with ladders and jumps, the look-around
// and peripheral vision systems, reaction-time based enemy recognition,
// aiming error, noise investigation, hiding spots, approach points, danger
// tracking and the Idle / Hunt / Attack / MoveTo / InvestigateNoise / Hide /
// Follow / UseEntity state machine.

#pragma once

#include "bot/bot.h"
#include "bot/bot_profile.h"
#include "bot/game_kind.h"
#include "bot/tsugibot_lift.h"
#include "bot/tsugibot_door.h"

class CTsugiBot;

class BotState
{
public:
	virtual ~BotState() {}
	virtual void OnEnter(CTsugiBot *me) {}
	virtual void OnUpdate(CTsugiBot *me) {}
	virtual void OnExit(CTsugiBot *me) {}
	virtual const char *GetName() const = 0;
};

class IdleState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual const char *GetName() const { return "Idle"; }
};

class HuntState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "Hunt"; }

	void ClearHuntArea() { m_huntArea = nullptr; }
	CNavArea *GetHuntArea() { return m_huntArea; }

private:
	CNavArea *m_huntArea;
	CountdownTimer m_scavengeCheckTimer;
};

class AttackState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "Attack"; }

	void SetCrouchAndHold(bool crouch) { m_crouchAndHold = crouch; }
	void StopAttacking(CTsugiBot *me);

protected:
	enum DodgeStateType
	{
		STEADY_ON,
		SLIDE_LEFT,
		SLIDE_RIGHT,
		JUMP,

		NUM_ATTACK_STATES
	} m_dodgeState;

	float m_nextDodgeStateTimestamp;
	CountdownTimer m_repathTimer;
	float m_scopeTimestamp;
	bool m_haveSeenEnemy;
	bool m_isEnemyHidden;
	float m_reacquireTimestamp;
	float m_pinnedDownTimestamp;
	bool m_crouchAndHold;
	bool m_didAmbushCheck;
	bool m_dodge;
	bool m_firstDodge;
	bool m_isCoward;
	CountdownTimer m_retreatTimer;
};

class InvestigateNoiseState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "InvestigateNoise"; }

private:
	void AttendCurrentNoise(CTsugiBot *me);
	Vector m_checkNoisePosition;
};

class MoveToState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "MoveTo"; }

	void SetGoalPosition(const Vector &pos) { m_goalPosition = pos; }
	void SetRouteType(RouteType route) { m_routeType = route; }

private:
	Vector m_goalPosition;
	RouteType m_routeType;
};

class HideState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "Hide"; }

public:
	void SetHidingSpot(const Vector &pos) { m_hidingSpot = pos; }
	const Vector &GetHidingSpot() const { return m_hidingSpot; }

	void SetSearchArea(CNavArea *area) { m_searchFromArea = area; }
	CNavArea *GetSearchArea() { return m_searchFromArea; }

	void SetSearchRange(float range) { m_range = range; }
	void SetDuration(float time) { m_duration = time; }
	void SetHoldPosition(bool hold) { m_isHoldingPosition = hold; }

	bool IsAtSpot() const { return m_isAtSpot; }

private:
	CNavArea *m_searchFromArea;
	float m_range;

	Vector m_hidingSpot;
	bool m_isAtSpot;
	float m_duration;
	bool m_isHoldingPosition;
	float m_holdPositionTime;
	bool m_heardEnemy;

	float m_firstHeardEnemyTime;
	int m_retry;
	Vector m_leaderAnchorPos;
};

class FollowState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "Follow"; }

	void SetLeader(edict_t *pLeader) { m_leader = pLeader; }

private:
	void ComputeLeaderMotionState(float leaderSpeed);

	EntityHandle<> m_leader;
	Vector m_lastLeaderPos;
	bool m_isStopped;
	float m_stoppedTimestamp;

	enum LeaderMotionStateType
	{
		INVALID,
		STOPPED,
		WALKING,
		RUNNING

	} m_leaderMotionState;

	IntervalTimer m_leaderMotionStateTime;

	bool m_isSneaking;
	float m_lastSawLeaderTime;
	CountdownTimer m_repathInterval;

	IntervalTimer m_walkTime;
	bool m_isAtWalkSpeed;

	float m_waitTime;
	CountdownTimer m_idleTimer;
};

class UseEntityState: public BotState
{
public:
	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "UseEntity"; }

	void SetEntity(edict_t *pEntity) { m_entity = pEntity; }

private:
	EntityHandle<> m_entity;
};

// Look for items and wall chargers and collect them, until combat starts
class ScavengeState: public BotState
{
public:
	ScavengeState() { memset(m_ignored, 0, sizeof(m_ignored)); }

	virtual void OnEnter(CTsugiBot *me);
	virtual void OnUpdate(CTsugiBot *me);
	virtual void OnExit(CTsugiBot *me);
	virtual const char *GetName() const { return "Scavenge"; }

	edict_t *FindTarget(CTsugiBot *me, float minScore);		// most worthwhile thing in sight to collect, or nullptr

private:
	float GetValue(CTsugiBot *me, edict_t *pEntity, bool *isCharger);
	bool SelectTarget(CTsugiBot *me);
	void GiveUpTarget(CTsugiBot *me);
	bool IsIgnored(const edict_t *pEntity) const;
	void Ignore(const edict_t *pEntity);

	EntityHandle<> m_target;
	bool m_isCharger;
	Vector m_targetPos;					// item origin, or charger center
	Vector m_goalPos;					// where we walk to
	CountdownTimer m_targetTimer;		// give up on the target when this runs out
	int m_collected;

	bool m_isCharging;
	float m_lastCharge;
	CountdownTimer m_chargeTimer;

	// targets we failed to collect, skipped for a while
	enum { MAX_IGNORED = 8 };
	struct IgnoredTarget
	{
		const edict_t *entity;
		float until;
	} m_ignored[MAX_IGNORED];
};

int GetBestArmedPriority(const CTsugiBot *me);	// priority of the best weapon we own and can fire, 0 if none
bool IsPoorlyArmed(const CTsugiBot *me);		// true if we only have weak weapons (or none with ammo)

// The bot
class CTsugiBot: public CBot
{
public:
	friend class ScavengeState;

	CTsugiBot();

	virtual void OnTakeDamage(edict_t *pAttacker, float flDamage);	// invoked when injured by something
	virtual void OnKilled(edict_t *pKiller);						// invoked when killed
	void OnTouch(edict_t *pOther);									// invoked when something touches us

	virtual bool Initialize(const BotProfile *profile, edict_t *pEdict);	// prepare bot for action
	virtual void SpawnBot();												// spawn the bot into the game

	virtual void Upkeep();													// lightweight maintenance, invoked frequently
	virtual void Update();													// heavyweight algorithms, invoked less often

	virtual void Walk();
	virtual bool Jump(bool mustJump = false);								// returns true if jump was started

	// long jump module (tsugibot_longjump.cpp)
	bool HasLongJump() const;												// do we carry the long jump module
	bool TryPathLongJump();													// long jump down our path, if it is safe to
	bool TryCombatLongJump(edict_t *pEnemy);								// long jump from side to side towards the enemy, if it is safe to
	bool IsLongJumping();													// in the air from a long jump
	virtual void OnLongJumpStarted();
	virtual bool IsLongJumpSafe(float yaw) const;

	virtual void OnEvent(GameEventType event, edict_t *pEntity = nullptr, edict_t *pOther = nullptr);	// invoked when event occurs in the game (some events have NULL entity)

	#define CHECK_FOV true
	virtual bool IsVisible(const Vector *pos, bool testFOV = false) const;										// return true if we can see the point
	virtual bool IsVisible(edict_t *pPlayer, bool testFOV = false, unsigned char *visParts = nullptr) const;	// return true if we can see any part of the player
	bool IsMonsterVisible(edict_t *pMonster, bool testFOV, unsigned char *visParts) const;

	virtual bool IsEnemyPartVisible(VisiblePartType part) const;			// if enemy is visible, return the part we see for our current enemy

public:
	void Disconnect();

	// behavior properties
	float GetCombatRange() const;
	bool IsRogue() const;					// return true if we dont listen to teammates
	void SetRogue(bool rogue);
	bool IsHurrying() const;				// return true if we are in a hurry
	void Hurry(float duration);				// force bot to hurry

	// behaviors
	void Idle();

	void Hide(CNavArea *searchFromArea = nullptr, float duration = -1.0f, float hideRange = 750.0f, bool holdPosition = false);	// DEPRECATED: Use TryToHide() instead
	#define USE_NEAREST true
	bool TryToHide(CNavArea *searchFromArea = nullptr, float duration = -1.0f, float hideRange = 750.0f, bool holdPosition = false, bool useNearest = false);	// try to hide nearby, return false if cannot
	void Hide(const Vector *hidingSpot, float duration = -1.0f, bool holdPosition = false);		// move to the given hiding place
	bool IsHiding() const;																		// returns true if bot is currently hiding
	bool IsAtHidingSpot() const;																// return true if we are hiding and at our hiding spot
	bool TryToRetreat();																		// retreat to a nearby hiding spot, away from enemies

	void Hunt();
	bool IsHunting() const;								// returns true if bot is currently hunting

	bool TryToScavenge(float minScore = 10.0f);			// start collecting items if any are worth it, return false if not
	void StopScavenging(bool nothingFound);				// back to Idle, and don't look again for a while if nothing was found
	bool IsScavenging() const;							// returns true if bot is currently collecting items

	void Attack(edict_t *victim);
	void FireWeaponAtEnemy();							// fire our active weapon towards our current enemy
	bool IsChargingWeapon() const { return m_chargeStartTime > 0.0f; }	// are we holding a weapon's charge button
	void StopAttacking();
	bool IsAttacking() const;							// returns true if bot is currently engaging a target

	void MoveTo(const Vector *pos, RouteType route = SAFEST_ROUTE);	// move to potentially distant position
	bool IsMovingTo() const;										// return true if we are in the MoveTo state

	void UseEntity(edict_t *pEntity);					// use the entity

	void Panic(edict_t *pEnemy);						// look around in panic
	void Follow(edict_t *pPlayer);						// begin following given Player
	void ContinueFollowing();							// continue following our leader after finishing what we were doing
	void StopFollowing();								// stop following
	bool IsFollowing() const;							// return true if we are following someone (not necessarily in the follow state)
	edict_t *GetFollowLeader();							// return the leader we are following
	float GetFollowDuration() const;					// return how long we've been following our leader
	bool CanAutoFollow() const;							// return true if we can auto-follow

	bool IsNotMoving() const;							// return true if we are currently standing still

	void AimAtEnemy();									// point our weapon towards our enemy
	void StopAiming();									// stop aiming at enemy
	bool IsAimingAtEnemy() const;						// returns true if we are trying to aim at an enemy

	bool IsSurprised() const;							// return true if we are "surprised"
	float GetSurpriseDelay() const;
	void ClearSurpriseDelay();

	float GetStateTimestamp() const;					// get time current state was entered

	bool IsBusy() const;								// return true if we are busy doing something important

	// high-level tasks
	enum TaskType
	{
		SEEK_AND_DESTROY,
		HOLD_POSITION,
		FOLLOW,
		MOVE_TO_LAST_KNOWN_ENEMY_POSITION,
		MOVE_TO_SNIPER_SPOT,
		SNIPING,
		USE_ENTITY,
		SCAVENGE,

		NUM_TASKS
	};

	void SetTask(TaskType task, edict_t *pEntity = nullptr);	// set our current "task"
	TaskType GetTask() const;
	edict_t *GetTaskEntity();

	// behavior modifiers
	enum DispositionType
	{
		ENGAGE_AND_INVESTIGATE,	// engage enemies on sight and investigate enemy noises
		OPPORTUNITY_FIRE,		// engage enemies on sight, but only look towards enemy noises, dont investigate
		SELF_DEFENSE,			// only engage if fired on, or very close to enemy
		IGNORE_ENEMIES,			// ignore all enemies - useful for ducking around corners, running away, etc

		NUM_DISPOSITIONS
	};

	void SetDisposition(DispositionType disposition);		// define how we react to enemies
	DispositionType GetDisposition() const;					// return enum describing current disposition

	void IgnoreEnemies(float duration);						// ignore enemies for a short duration

	enum MoraleType
	{
		TERRIBLE = -3,
		BAD = -2,
		NEGATIVE = -1,
		NEUTRAL = 0,
		POSITIVE = 1,
		GOOD = 2,
		EXCELLENT = 3,
	};

	MoraleType GetMorale() const;							// return enum describing current morale
	void IncreaseMorale();
	void DecreaseMorale();

	// listening for noises
	bool IsNoiseHeard() const;								// return true if we have heard a noise
	bool ShouldInvestigateNoise(float *retNoiseDist = nullptr);
	void InvestigateNoise();								// investigate recent enemy noise
	const Vector *GetNoisePosition() const;					// return position of last heard noise, or NULL if none heard
	CNavArea *GetNoiseArea() const;							// return area where noise was heard
	void ForgetNoise();										// clear the last heard noise
	bool CanSeeNoisePosition() const;						// return true if we directly see where we think the noise came from
	float GetNoiseRange() const;							// return approximate distance to last noise heard

	bool CanHearNearbyEnemyGunfire(float range = -1.0f) const;	// return true if we hear nearby threatening enemy gunfire within given range (-1 == infinite)
	PriorityType GetNoisePriority() const;						// return priority of last heard noise

	// enemies
	void SetEnemy(edict_t *pEnemy);							// set given player as our current enemy
	edict_t *GetEnemy();
	int GetNearbyEnemyCount() const;						// return max number of nearby enemies we've seen recently
	unsigned int GetEnemyPlace() const;						// return location where we see the majority of our enemies

	int GetNearbyFriendCount() const;						// return number of nearby teammates
	edict_t *GetClosestVisibleFriend() const;				// return the closest friend that we can see
	edict_t *GetClosestVisibleHumanFriend() const;			// return the closest human friend that we can see

	bool IsOutnumbered() const;								// return true if we are outnumbered by enemies
	int OutnumberedCount() const;							// return number of enemies we are outnumbered by

	void UpdateReactionQueue();								// update our reaction time queue
	edict_t *GetRecognizedEnemy();							// return the most dangerous threat we are "conscious" of
	bool IsRecognizedEnemyReloading();						// return true if the enemy we are "conscious" of is reloading
	float GetRangeToNearestRecognizedEnemy();				// return distance to closest enemy we are "conscious" of

	edict_t *GetAttacker() const;							// return last enemy that hurt us
	float GetTimeSinceAttacked() const;						// return duration since we were last injured by an attacker
	float GetFirstSawEnemyTimestamp() const;				// time since we saw any enemies
	float GetLastSawEnemyTimestamp() const;
	float GetTimeSinceLastSawEnemy() const;
	float GetTimeSinceAcquiredCurrentEnemy() const;
	bool HasNotSeenEnemyForLongTime() const;				// return true if we haven't seen an enemy for "a long time"
	const Vector &GetLastKnownEnemyPosition() const;
	bool IsEnemyVisible() const;							// is our current enemy visible
	float GetEnemyDeathTimestamp() const;
	bool IsFriendInLineOfFire();							// return true if a friend is in our weapon's way
	bool IsAwareOfEnemyDeath() const;						// return true if we *noticed* that our enemy died
	int GetLastVictimID() const;							// return the ID (entindex) of the last victim we killed, or zero

	bool CanSeeSniper() const;								// return true if we can see an enemy sniper
	bool HasSeenSniperRecently() const;						// return true if we have seen a sniper recently

	// navigation
	bool HasPath() const;
	void DestroyPath();

	float GetFeetZ() const;									// return Z of bottom of feet

	void OnDestroyNavDataNotify(NavNotifyDestroyType navNotifyType, void *dead);
	void RemovePath(CNavArea *area);
	void RemoveHidingSpot(HidingSpot *spot);

	enum PathResult
	{
		PROGRESSING,	// we are moving along the path
		END_OF_PATH,	// we reached the end of the path
		PATH_FAILURE,	// we failed to reach the end of the path
	};

	#define NO_SPEED_CHANGE false
	PathResult UpdatePathMovement(bool allowSpeedChange = true);				// move along our computed path - if allowSpeedChange is true, bot will walk when near goal to ensure accuracy

	bool AStarSearch(CNavArea *startArea, CNavArea *goalArea);					// find shortest path from startArea to goalArea - don't actually buid the path
	bool ComputePath(CNavArea *goalArea, const Vector *goal, RouteType route);	// compute path to goal position
	bool StayOnNavMesh();
	CNavArea *GetLastKnownArea() const;									// return the last area we know we were inside of
	const Vector &GetPathEndpoint() const;
	CNavArea *GetPathEndArea() const { return HasPath() ? m_path[m_pathLength - 1].area : nullptr; }	// area our current path actually ends in
	bool IsRepathAllowed() const { return m_repathTimer.IsElapsed(); }	// false while ComputePath is throttled								// return final position of our current path
	float GetPathDistanceRemaining() const;								// eturn estimated distance left to travel along path
	void ResetStuckMonitor();
	bool IsAreaVisible(CNavArea *area) const;							// is any portion of the area visible to this bot
	const Vector &GetPathPosition(int numpath) const;
	bool GetSimpleGroundHeightWithFloor(const Vector *pos, float *height, Vector *normal = nullptr);	// find "simple" ground height, treating current nav area as part of the floor

	Place GetPlace() const;												// get our current place

	bool IsUsingLadder() const;											// returns true if we are in the process of negotiating a ladder
	void GetOffLadder();

	bool IsUsingLift() const { return m_pathLift >= 0; }				// are we waiting for, or riding, a lift on our path
	bool IsLiftAvoided(int lift) const;									// did we give up on this lift a short while ago
	bool IsDoorAvoided(int door) const;									// did we fail to open this door a short while ago
	float GetDoorPathCost(const CNavArea *from, const CNavArea *to) const;	// extra path cost of the shut doors between two areas, negative if we can't open one

	void SetGoalEntity(edict_t *pEntity);
	edict_t *GetGoalEntity();

	bool IsNearJump() const;											// return true if nearing a jump in the path
	float GetApproximateFallDamage(float height) const;					// return how much damage will will take from the given fall height

	void ForceRun(float duration);										// force the bot to run if it moves for the given duration
	void Wiggle();														// random movement, for getting un-stuck

	bool IsFriendInTheWay(const Vector *goalPos) const;					// return true if a friend is between us and the given position
	void FeelerReflexAdjustment(Vector *goalPosition);					// do reflex avoidance movements if our "feelers" are touched

	// looking around
	void SetLookAngles(float yaw, float pitch);			// set our desired look angles
	void UpdateLookAngles();							// move actual view angles towards desired ones
	void UpdateLookAround(bool updateNow = false);		// update "looking around" mechanism
	void InhibitLookAround(float duration);				// block all "look at" and "looking around" behavior for given duration - just look ahead

	// TODO: Clean up notion of "forward angle" and "look ahead angle"
	void SetForwardAngle(float angle);					// define our forward facing
	void SetLookAheadAngle(float angle);				// define default look ahead angle

	// look at the given point in space for the given duration (-1 means forever)
	void SetLookAt(const char *desc, const Vector *pos, PriorityType pri, float duration = -1.0f, bool clearIfClose = false, float angleTolerance = 5.0f);
	void ClearLookAt();												// stop looking at a point in space and just look ahead
	bool IsLookingAtSpot(PriorityType pri = PRIORITY_LOW) const;	// return true if we are looking at spot with equal or higher priority
	bool IsViewMoving(float angleVelThreshold = 1.0f) const;		// returns true if bot's view angles are rotating (not still)

	const Vector &GetEyePosition() const
	{
		m_eyePos = pev->origin + pev->view_ofs;
		return m_eyePos;
	}

	float ComputeWeaponSightRange();					// return line-of-sight distance to obstacle along weapon fire ray

	bool IsSignificantlyCloser(const edict_t *testPlayer, const edict_t *referencePlayer) const;	// return true if testPlayer is significantly closer than referencePlayer

	// approach points
	void ComputeApproachPoints();						// determine the set of "approach points" representing where the enemy can enter this region
	void UpdateApproachPoints();						// recompute the approach point set if we have moved far enough to invalidate the current ones
	void ClearApproachPoints();
	void DrawApproachPoints();							// for debugging
	float GetHidingSpotCheckTimestamp(HidingSpot *spot) const;	// return time when given spot was last checked
	void SetHidingSpotCheckTimestamp(HidingSpot *spot);			// set the timestamp of the given spot to now

	// weapon query and equip
	#define MUST_EQUIP true
	void EquipBestWeapon(bool mustEquip = false);		// equip the best weapon we are carrying that has ammo
	void EquipPistol();									// equip our pistol
	void EquipKnife();									// equip our melee weapon
	bool EquipGrenade();								// equip a grenade, return false if we cant

	bool IsUsingKnife() const;							// returns true if we have a melee weapon equipped
	bool IsUsingPistol() const;							// returns true if we have pistol equipped
	bool IsUsingGrenade() const;						// returns true if we have grenade equipped
	bool IsUsingSniperRifle() const;					// returns true if using a "sniper" rifle
	bool IsUsingExplosive() const;						// returns true if using a splash damage launcher
	bool IsSniper() const;								// return true if we have a sniper rifle in our inventory
	bool IsSniping() const;								// return true if we are actively sniping (moving to sniper spot or settled in)
	bool IsUsingShotgun() const;						// returns true if using a shotgun
	bool IsUsingMachinegun() const;						// returns true if using an automatic weapon
	bool HasGrenade() const;							// return true if we have a grenade in our inventory

	void StartRapidFire();
	void StopRapidFire();
	bool IsRapidFiring() const;

	enum ZoomType { NO_ZOOM, LOW_ZOOM, HIGH_ZOOM };
	ZoomType GetZoomLevel() const;						// return the current zoom level of our weapon

	bool AdjustZoom(float range);						// change our zoom level to be appropriate for the given range

	bool IsPrimaryWeaponEmpty() const;					// return true if we have no usable gun at all
	bool IsPistolEmpty() const;							// return true if secondary weapon doesn't exist or is totally out of ammo

	void ResetValues();									// reset internal data to initial state
	void BotDeathThink();
	edict_t *FindNearbyPlayer();

	// respawn handling for mods that need a button press to respawn
	void DeadUpkeep();

private:
	friend class CTsugiBotManager;

	// TODO: Get rid of these
	friend class AttackState;

	char m_name[64];						// copied from STRING(pev->netname) for debugging

	// behavior properties
	float m_combatRange;					// desired distance between us and them during gunplay
	mutable bool m_isRogue;					// if true, the bot is a "rogue" and listens to no-one
	mutable CountdownTimer m_rogueTimer;
	MoraleType m_morale;					// our current morale, based on our win/loss history

	// TODO: implement through CountdownTimer
	float m_surpriseDelay;					// when we were surprised
	float m_surpriseTimestamp;

	bool m_isFollowing;						// true if we are following someone
	EntityHandle<> m_leader;				// the ID of who we are following
	float m_followTimestamp;				// when we started following
	float m_allowAutoFollowTime;			// time when we can auto follow

	CountdownTimer m_hurryTimer;			// if valid, bot is in a hurry

	// instances of each possible behavior state, to avoid dynamic memory allocation during runtime
	IdleState m_idleState;
	HuntState m_huntState;
	AttackState m_attackState;
	InvestigateNoiseState m_investigateNoiseState;
	MoveToState m_moveToState;
	HideState m_hideState;
	FollowState m_followState;
	UseEntityState m_useEntityState;
	ScavengeState m_scavengeState;
	CountdownTimer m_scavengeCooldown;			// don't look for items until this runs out

	// TODO: Allow multiple simultaneous state machines (look around, etc)
	void SetState(BotState *state);				// set the current behavior state
	BotState *m_state;							// current behavior state
	float m_stateTimestamp;						// time state was entered
	bool m_isAttacking;							// if true, special Attack state is overriding the state machine

	TaskType m_task;							// our current task
	EntityHandle<> m_taskEntity;				// an entity used for our task

	// navigation
	Vector m_goalPosition;
	EntityHandle<> m_goalEntity;
	void MoveTowardsPosition(const Vector *pos, bool allowJump = true);	// move towards position, independant of view angle - jumps over gaps and up ledges unless told not to
	void MoveAwayFromPosition(const Vector *pos);				// move away from position, independant of view angle
	void StrafeAwayFromPosition(const Vector *pos);				// strafe (sidestep) away from position, independant of view angle
	void StuckCheck();											// check if we have become stuck

	CNavArea *m_currentArea;					// the nav area we are standing on
	CNavArea *m_lastKnownArea;					// the last area we were in
	EntityHandle<> m_avoid;						// higher priority player we need to make way for
	float m_avoidTimestamp;
	bool m_isJumpCrouching;

	bool CanStartLongJump(float minSpeed);
	bool CheckLongJump(float yaw, Vector *landing) const;	// simulate a long jump: is it safe, where does it land
	float m_nextLongJumpTimestamp;			// no long jump before this time
	float m_nextLongJumpCheckTimestamp;		// don't look for a place to long jump to before this time
	int m_longJumpSide;						// side of the enemy the next combat long jump goes to (1 left, -1 right)
	int m_longJumpPathIndex;				// path index a pending path long jump lands at
	const CNavArea *m_longJumpPathArea;		// and the area at that index
	bool m_isJumpCrouched;
	float m_jumpCrouchTimestamp;

	// path navigation data
	enum { MAX_PATH_LENGTH = 256 };
	struct ConnectInfo
	{
		CNavArea *area;				// the area along the path
		NavTraverseType how;		// how to enter this area from the previous one
		Vector pos;					// our movement goal position at this point in the path
		const CNavLadder *ladder;	// if "how" refers to a ladder, this is it
	}
	m_path[MAX_PATH_LENGTH];
	int m_pathLength;
	int m_pathIndex;
	float m_areaEnteredTimestamp;

	// lift riding
	int m_pathLift;								// index of the lift we are waiting for or riding, or -1
	int m_pathLiftIndex;						// path index of the area the lift takes us to
	int m_liftFromStop;							// the stop we get on at
	int m_liftToStop;							// the stop we get off at
	bool m_liftRide;							// false: we only wait for the lift to come to our floor, then walk on
	float m_liftTimestamp;						// when we started on this lift
	int m_liftTimestampLift;					// the lift m_liftTimestamp is for
	float m_liftActiveTimestamp;				// last time we worked on a lift
	float m_liftPressTimestamp;					// last time we pressed a button (or jumped, or used) to move the lift
	edict_t *m_liftButton;						// the button we are going to press
	float m_liftButtonTimestamp;				// when we picked it

	enum { MAX_AVOIDED_LIFTS = 4 };
	struct AvoidedLift
	{
		int lift;
		float until;
	}
	m_avoidedLift[MAX_AVOIDED_LIFTS];

	// opening doors
	int m_door;									// index of the last door we worked on, or -1
	int m_doorTries;							// times we used it, or pressed a button for it, and it stayed shut
	float m_doorTimestamp;						// when we started on it
	float m_doorActiveTimestamp;				// last time we worked on it
	float m_doorPressTimestamp;					// last time we used it or pressed its button
	float m_doorPatience;						// how long it may take to move after that
	edict_t *m_doorButton;						// the button we are walking to
	float m_doorButtonTimestamp;				// when we picked it
	enum { MAX_DOOR_ROUTE = 32 };
	Vector m_doorRoute[MAX_DOOR_ROUTE];			// the way to it, apart from our path
	int m_doorRouteLength;
	int m_doorRouteIndex;

	enum { MAX_AVOIDED_DOORS = 4 };
	struct AvoidedDoor
	{
		int door;
		float until;
	}
	m_avoidedDoor[MAX_AVOIDED_DOORS];
	void BuildTrivialPath(const Vector *goal);									// build trivial path to goal, assuming we are already in the same area

	CountdownTimer m_repathTimer;												// must have elapsed before bot can pathfind again

	bool ComputePathPositions();												// determine actual path positions bot will move between along the path
	void SetupLadderMovement();

	// lifts (tsugibot_lift.cpp)
	bool IsPathBreak(int index) const											// must we stop at this path point (ladder, jump, lift)
	{
		return m_path[index].ladder || (m_path[index].area->GetAttributes() & NAV_JUMP) || m_path[index].how == GO_LIFT;
	}
	void SetupLiftMovement();													// the next leg of our path rides a lift
	bool UpdateLiftMovement();													// call, board and ride lifts - returns true while it drives our movement
	void ClearLiftMovement();
	void MoveLiftStep(const Vector *pos);										// careful movement next to a lift shaft
	void AvoidLift(int lift, float duration);
	void WaitForLift(CLift *lift, int stop);									// stand by the shaft, calling the lift to 'stop'
	void SendLift(CLift *lift);													// we are on the lift at its first stop: get it moving
	edict_t *FindLiftButton(const CLift *lift, bool onLift) const;				// a button that fires the lift we can reach from here
	bool PressLiftButton(edict_t *pButton, const CLift *stayOn = nullptr);		// walk up to a button and use it - returns true when pressed
	Vector ComputeLiftWaitPosition(const CLift *lift, int stop) const;

	// doors (tsugibot_door.cpp)
	void ResetDoorMovement();
	bool UpdateDoorMovement();													// open the shut doors on our path - returns true while it drives our movement
	int FindDoorOnPath(float maxRange, Vector *crossing = nullptr) const;		// first shut or moving door on our path, or -1
	bool FindDoorButton(const CDoor *door);										// pick a button in sight or close by, and the way to it
	bool PressDoorButton();														// walk to it and press it - returns true when pressed
	void ResumePathAfterDoorButton();
	void AvoidDoor(int door, float duration);
	void GiveUpOnDoor();														// destroys the path

	void SetPathIndex(int newIndex);											// set the current index along the path
	void DrawPath();
	int FindOurPositionOnPath(Vector *close, bool local = false) const;										// compute the closest point to our current position on our path
	int FindPathPoint(float aheadRange, Vector *point, int *prevIndex = nullptr);							// compute a point a fixed distance ahead along our path.
	bool FindClosestPointOnPath(const Vector *worldPos, int startIndex, int endIndex, Vector *close) const;	// compute closest point on path to given point
	bool IsStraightLinePathWalkable(const Vector *goal) const;												// test for un-jumpable height change, or unrecoverable fall

	mutable CountdownTimer m_avoidFriendTimer;	// used to throttle how often we check for friends in our path
	mutable bool m_isFriendInTheWay;			// true if a friend is blocking our path
	CountdownTimer m_politeTimer;				// we'll wait for friend to move until this runs out
	bool m_isWaitingBehindFriend;				// true if we are waiting for a friend to move

	#define ONLY_JUMP_DOWN true
	bool DiscontinuityJump(float ground, bool onlyJumpDown = false, bool mustJump = false);		// check if we need to jump due to height change

	enum LadderNavState
	{
		APPROACH_ASCENDING_LADDER,		// prepare to scale a ladder
		APPROACH_DESCENDING_LADDER,		// prepare to go down ladder
		FACE_ASCENDING_LADDER,
		FACE_DESCENDING_LADDER,
		MOUNT_ASCENDING_LADDER,			// move toward ladder until "on" it
		MOUNT_DESCENDING_LADDER,		// move toward ladder until "on" it
		ASCEND_LADDER,					// go up the ladder
		DESCEND_LADDER,					// go down the ladder
		DISMOUNT_ASCENDING_LADDER,		// get off of the ladder
		DISMOUNT_DESCENDING_LADDER,		// get off of the ladder
		MOVE_TO_DESTINATION,			// dismount ladder and move to destination area
	}
	m_pathLadderState;
	bool m_pathLadderFaceIn;						// if true, face towards ladder, otherwise face away
	const CNavLadder *m_pathLadder;					// the ladder we need to use to reach the next area
	bool UpdateLadderMovement();					// called by UpdatePathMovement()
	NavRelativeDirType m_pathLadderDismountDir;		// which way to dismount
	float m_pathLadderDismountTimestamp;			// time when dismount started
	float m_pathLadderEnd;							// if ascending, z of top, if descending z of bottom
	void ComputeLadderEndpoint(bool isAscending);
	float m_pathLadderTimestamp;					// time when we started using ladder - for timeout check

	CountdownTimer m_mustRunTimer;					// if nonzero, bot cannot walk

	// listening mechanism
	Vector m_noisePosition;				// position we last heard non-friendly noise
	float m_noiseTimestamp;				// when we heard it (can get zeroed)
	CNavArea *m_noiseArea;				// the nav area containing the noise
	float m_noiseCheckTimestamp;
	PriorityType m_noisePriority;		// priority of currently heard noise
	bool UpdateLookAtNoise();			// return true if we decided to look towards the most recent noise source
	bool m_isNoiseTravelRangeChecked;

	// "looking around" mechanism
	float m_lookAroundStateTimestamp;	// time of next state change
	float m_lookAheadAngle;				// our desired forward look angle
	float m_forwardAngle;				// our current forward facing direction
	float m_inhibitLookAroundTimestamp;	// time when we can look around again

	enum LookAtSpotState
	{
		NOT_LOOKING_AT_SPOT,	// not currently looking at a point in space
		LOOK_TOWARDS_SPOT,		// in the process of aiming at m_lookAtSpot
		LOOK_AT_SPOT,			// looking at m_lookAtSpot
		NUM_LOOK_AT_SPOT_STATES
	}
	m_lookAtSpotState;
	Vector m_lookAtSpot;						// the spot we're currently looking at
	PriorityType m_lookAtSpotPriority;
	float m_lookAtSpotDuration;					// how long we need to look at the spot
	float m_lookAtSpotTimestamp;				// when we actually began looking at the spot
	float m_lookAtSpotAngleTolerance;			// how exactly we must look at the spot
	bool m_lookAtSpotClearIfClose;				// if true, the look at spot is cleared if it gets close to us
	const char *m_lookAtDesc;					// for debugging
	void UpdateLookAt();
	void UpdatePeripheralVision();				// update enounter spot timestamps, etc
	float m_peripheralTimestamp;

	enum { MAX_APPROACH_POINTS = 16 };
	Vector m_approachPoint[MAX_APPROACH_POINTS];
	unsigned char m_approachPointCount;
	Vector m_approachPointViewPosition;			// the position used when computing current approachPoint set
	bool BendLineOfSight(const Vector *eye, const Vector *point, Vector *bend) const;	// "bend" our line of sight until we can see the target point. Return bend point, false if cant bend.
	bool FindApproachPointNearestPath(Vector *pos);										// find the approach point that is nearest to our current path, ahead of us

	SpotEncounter *m_spotEncounter;				// the spots we will encounter as we move thru our current area
	float m_spotCheckTimestamp;					// when to check next encounter spot

	// TODO: Add timestamp for each possible client to hiding spots
	enum { MAX_CHECKED_SPOTS = 64 };
	struct HidingSpotCheckInfo
	{
		HidingSpot *spot;
		float timestamp;
	}
	m_checkedHidingSpot[MAX_CHECKED_SPOTS];
	int m_checkedHidingSpotCount;

	// view angle mechanism
	float m_lookPitch;						// our desired look pitch angle
	float m_lookPitchVel;
	float m_lookYaw;						// our desired look yaw angle
	float m_lookYawVel;

	// aim angle mechanism
	mutable Vector m_eyePos;
	Vector m_aimOffset;						// current error added to victim's position to get actual aim spot
	Vector m_aimOffsetGoal;					// desired aim offset
	float m_aimOffsetTimestamp;				// time of next offset adjustment
	float m_aimSpreadTimestamp;				// time used to determine max spread as it begins to tighten up
	void SetAimOffset(float accuracy);		// set the current aim offset
	void UpdateAimOffset();					// wiggle aim error based on m_accuracy
	Vector m_aimSpot;						// the spot we are currently aiming to fire at

	// attack state data
	DispositionType m_disposition;				// how we will react to enemies
	CountdownTimer m_ignoreEnemiesTimer;		// how long will we ignore enemies
	mutable EntityHandle<> m_enemy;				// our current enemy
	bool m_isEnemyVisible;						// result of last visibility test on enemy
	unsigned char m_visibleEnemyParts;			// which parts of the visible enemy do we see
	Vector m_lastEnemyPosition;					// last place we saw the enemy
	float m_lastSawEnemyTimestamp;
	float m_firstSawEnemyTimestamp;
	float m_currentEnemyAcquireTimestamp;
	float m_enemyDeathTimestamp;			// if m_enemy is dead, this is when he died
	bool m_isLastEnemyDead;					// true if we killed or saw our last enemy die
	int m_nearbyEnemyCount;					// max number of enemies we've seen recently
	unsigned int m_enemyPlace;				// the location where we saw most of our enemies

	struct WatchInfo
	{
		float timestamp;
		bool isEnemy;
	}
	m_watchInfo[MAX_CLIENTS];

	int m_nearbyFriendCount;										// number of nearby teammates
	mutable EntityHandle<> m_closestVisibleFriend;					// the closest friend we can see
	mutable EntityHandle<> m_closestVisibleHumanFriend;				// the closest human friend we can see

	IntervalTimer m_attentionInterval;								// time between attention checks

	EntityHandle<> m_attacker;				// last enemy that hurt us (may not be same as m_enemy)
	float m_attackedTimestamp;				// when we were hurt by the m_attacker

	int m_lastVictimID;						// the entindex of the last victim we killed, or zero
	bool m_isAimingAtEnemy;					// if true, we are trying to aim at our enemy
	bool m_isRapidFiring;					// if true, RunUpkeep() will toggle our primary attack as fast as it can
	IntervalTimer m_equipTimer;				// how long have we had our current weapon equipped
	bool DoEquip(const BotWeaponInfo *pWeapon);	// equip the given item

	void ReloadCheck();						// reload our weapon if we must
	float m_fireWeaponTimestamp;

	// charged fire (see BotWeaponCharge)
	bool ShouldChargeWeapon(const BotWeaponInfo *weapon, float rangeToEnemy) const;	// charge this shot instead of a quick one
	void StartChargingWeapon(const BotWeaponInfo *weapon);
	void ReleaseChargedWeapon();				// let go of the charge button: the weapon fires
	void StopChargingWeapon();					// forget the charge (the game already dropped or fired it)
	void UpdateChargedFire();					// hold, aim and release a charge, invoked every Upkeep
	bool CanShootThroughWall(const Vector &target, float maxThickness);
	bool IsAimOnTarget(const Vector &spot, float halfSize) const;	// is our view (yaw) on the given spot

	// other fire modes (see BotWeaponAltFire)
	bool ShouldUseAltFire(const BotWeaponInfo *weapon, float rangeToEnemy) const;	// would the other mode beat the primary fire here
	void AttackWith(const BotWeaponInfo *weapon, float rangeToEnemy);				// pull the right trigger for this range
	float GetProjectileLift(const BotWeaponInfo *weapon, float rangeToEnemy) const;	// how far above the target to aim a lobbed shot, 0 = not lobbing

	float m_chargeStartTime;				// when we started holding the charge button, 0 = not charging
	int m_chargeWeaponId;					// the weapon we are charging
	bool m_isChargeWallShot;				// we're about to fire our charge at an enemy behind a wall

	bool m_isEnemySniperVisible;			// do we see an enemy sniper right now
	CountdownTimer m_sawEnemySniperTimer;	// tracking time since saw enemy sniper

	// reaction time system
	enum { MAX_ENEMY_QUEUE = 20 };
	struct ReactionState
	{
		// NOTE: player position & orientation is not currently stored separately
		EntityHandle<> player;
		bool isReloading;
	}
	m_enemyQueue[MAX_ENEMY_QUEUE];			// round-robin queue for simulating reaction times
	unsigned char m_enemyQueueIndex;
	unsigned char m_enemyQueueCount;
	unsigned char m_enemyQueueAttendIndex;	// index of the timeframe we are "conscious" of

	edict_t *FindMostDangerousThreat();		// return most dangerous threat in my field of view (feeds into reaction time queue)

	// stuck detection
	bool m_isStuck;
	float m_stuckTimestamp;					// time when we got stuck
	Vector m_stuckSpot;						// the location where we became stuck
	NavRelativeDirType m_wiggleDirection;
	float m_wiggleTimestamp;
	float m_stuckJumpTimestamp;				// time for next jump when stuck

	enum { MAX_VEL_SAMPLES = 5 };
	float m_avgVel[MAX_VEL_SAMPLES];
	int m_avgVelIndex;
	int m_avgVelCount;
	Vector m_lastOrigin;

	// respawn handling
	float m_respawnPressTimestamp;
	bool m_wasAlive;

	bool IsNoticable(const edict_t *pPlayer, unsigned char visibleParts) const;	// return true if we "notice" given player
};

// Inlines
inline float CTsugiBot::GetCombatRange() const
{
	return m_combatRange;
}

inline void CTsugiBot::SetRogue(bool rogue)
{
	m_isRogue = rogue;
}

inline void CTsugiBot::Hurry(float duration)
{
	m_hurryTimer.Start(duration);
}

inline bool CTsugiBot::IsFollowing() const
{
	return m_isFollowing;
}

inline edict_t *CTsugiBot::GetFollowLeader()
{
	return m_leader;
}

inline float CTsugiBot::GetFollowDuration() const
{
	return gpGlobals->time - m_followTimestamp;
}

inline bool CTsugiBot::CanAutoFollow() const
{
	return (gpGlobals->time > m_allowAutoFollowTime);
}

inline void CTsugiBot::AimAtEnemy()
{
	m_isAimingAtEnemy = true;
}

inline void CTsugiBot::StopAiming()
{
	m_isAimingAtEnemy = false;
}

inline bool CTsugiBot::IsAimingAtEnemy() const
{
	return m_isAimingAtEnemy;
}

inline bool CTsugiBot::IsSurprised() const
{
	if (gpGlobals->time - m_surpriseTimestamp < 5.0f)
		return true;

	return false;
}

inline float CTsugiBot::GetSurpriseDelay() const
{
	if (!IsSurprised())
		return 0.0f;

	return m_surpriseDelay;
}

inline void CTsugiBot::ClearSurpriseDelay()
{
	m_surpriseDelay = 0.0f;
	m_surpriseTimestamp = 0.0f;
}

inline float CTsugiBot::GetStateTimestamp() const
{
	return m_stateTimestamp;
}

inline CTsugiBot::MoraleType CTsugiBot::GetMorale() const
{
	return m_morale;
}

inline bool CTsugiBot::IsNoiseHeard() const
{
	if (m_noiseTimestamp <= 0.0f)
		return false;

	// primitive reaction time simulation - cannot "hear" noise until reaction time has elapsed
	if (gpGlobals->time - m_noiseTimestamp >= GetProfile()->GetReactionTime())
		return true;

	return false;
}

inline void CTsugiBot::SetTask(TaskType task, edict_t *pEntity)
{
	m_task = task;
	m_taskEntity = pEntity;
}

inline CTsugiBot::TaskType CTsugiBot::GetTask() const
{
	return m_task;
}

inline edict_t *CTsugiBot::GetTaskEntity()
{
	return m_taskEntity;
}

inline CNavArea *CTsugiBot::GetNoiseArea() const
{
	return m_noiseArea;
}

inline void CTsugiBot::ForgetNoise()
{
	m_noiseTimestamp = 0.0f;
}

inline PriorityType CTsugiBot::GetNoisePriority() const
{
	return m_noisePriority;
}

inline edict_t *CTsugiBot::GetEnemy()
{
	return m_enemy;
}

inline int CTsugiBot::GetNearbyEnemyCount() const
{
	return Q_min(GetEnemiesRemaining(), m_nearbyEnemyCount);
}

inline unsigned int CTsugiBot::GetEnemyPlace() const
{
	return m_enemyPlace;
}

inline int CTsugiBot::GetNearbyFriendCount() const
{
	return Q_min(GetFriendsRemaining(), m_nearbyFriendCount);
}

inline edict_t *CTsugiBot::GetClosestVisibleFriend() const
{
	return m_closestVisibleFriend;
}

inline edict_t *CTsugiBot::GetClosestVisibleHumanFriend() const
{
	return m_closestVisibleHumanFriend;
}

inline float CTsugiBot::GetTimeSinceAttacked() const
{
	return gpGlobals->time - m_attackedTimestamp;
}

inline float CTsugiBot::GetFirstSawEnemyTimestamp() const
{
	return m_firstSawEnemyTimestamp;
}

inline float CTsugiBot::GetLastSawEnemyTimestamp() const
{
	return m_lastSawEnemyTimestamp;
}

inline float CTsugiBot::GetTimeSinceLastSawEnemy() const
{
	return gpGlobals->time - m_lastSawEnemyTimestamp;
}

inline float CTsugiBot::GetTimeSinceAcquiredCurrentEnemy() const
{
	return gpGlobals->time - m_currentEnemyAcquireTimestamp;
}

inline const Vector &CTsugiBot::GetLastKnownEnemyPosition() const
{
	return m_lastEnemyPosition;
}

inline bool CTsugiBot::IsEnemyVisible() const
{
	return m_isEnemyVisible;
}

inline float CTsugiBot::GetEnemyDeathTimestamp() const
{
	return m_enemyDeathTimestamp;
}

inline int CTsugiBot::GetLastVictimID() const
{
	return m_lastVictimID;
}

inline bool CTsugiBot::CanSeeSniper() const
{
	return m_isEnemySniperVisible;
}

inline bool CTsugiBot::HasSeenSniperRecently() const
{
	return !m_sawEnemySniperTimer.IsElapsed();
}

inline bool CTsugiBot::HasPath() const
{
	return m_pathLength != 0;
}

inline void CTsugiBot::DestroyPath()
{
	m_pathLength = 0;
	m_pathLadder = nullptr;
	m_pathLift = -1;
	m_liftButton = nullptr;
}

inline CNavArea *CTsugiBot::GetLastKnownArea() const
{
	return m_lastKnownArea;
}

inline const Vector &CTsugiBot::GetPathEndpoint() const
{
	return m_path[m_pathLength - 1].pos;
}

inline const Vector &CTsugiBot::GetPathPosition(int numpath) const
{
	return m_path[numpath].pos;
}

inline bool CTsugiBot::IsUsingLadder() const
{
	return m_pathLadder != nullptr;
}

inline void CTsugiBot::SetGoalEntity(edict_t *pEntity)
{
	m_goalEntity = pEntity;
}

inline edict_t *CTsugiBot::GetGoalEntity()
{
	return m_goalEntity;
}

inline void CTsugiBot::ForceRun(float duration)
{
	Run();
	m_mustRunTimer.Start(duration);
}

inline void CTsugiBot::SetLookAngles(float yaw, float pitch)
{
	m_lookYaw = yaw;
	m_lookPitch = pitch;
}

inline void CTsugiBot::SetForwardAngle(float angle)
{
	m_forwardAngle = angle;
}

inline void CTsugiBot::SetLookAheadAngle(float angle)
{
	m_lookAheadAngle = angle;
}

inline void CTsugiBot::ClearLookAt()
{
	m_lookAtSpotState = NOT_LOOKING_AT_SPOT;
	m_lookAtDesc = nullptr;
}

inline bool CTsugiBot::IsLookingAtSpot(PriorityType pri) const
{
	if (m_lookAtSpotState != NOT_LOOKING_AT_SPOT && m_lookAtSpotPriority >= pri)
		return true;

	return false;
}

inline bool CTsugiBot::IsViewMoving(float angleVelThreshold) const
{
	if (m_lookYawVel < angleVelThreshold && m_lookYawVel > -angleVelThreshold &&
		m_lookPitchVel < angleVelThreshold && m_lookPitchVel > -angleVelThreshold)
	{
		return false;
	}

	return true;
}

inline bool CTsugiBot::IsSignificantlyCloser(const edict_t *testPlayer, const edict_t *referencePlayer) const
{
	if (!referencePlayer || !testPlayer)
		return true;

	float testDist = (pev->origin - testPlayer->v.origin).Length();
	float referenceDist = (pev->origin - referencePlayer->v.origin).Length();

	const float significantRangeFraction = 0.7f;
	if (testDist < referenceDist * significantRangeFraction)
		return true;

	return false;
}

inline void CTsugiBot::ClearApproachPoints()
{
	m_approachPointCount = 0;
}

inline void CTsugiBot::StartRapidFire()
{
	m_isRapidFiring = true;
}

inline void CTsugiBot::StopRapidFire()
{
	m_isRapidFiring = false;
}

inline CTsugiBot::ZoomType CTsugiBot::GetZoomLevel() const
{
	if (pev->fov <= 0.0f || pev->fov > 60.0f)
		return NO_ZOOM;

	if (pev->fov > 25.0f)
		return LOW_ZOOM;

	return HIGH_ZOOM;
}

inline float CTsugiBot::GetFeetZ() const
{
	if (IsCrouching())
	{
		const Vector crouch(0, 0, -StepHeight);
		return (pev->origin + crouch).z;
	}
	else
	{
		const Vector stand(0, 0, -HalfHumanHeight);
		return (pev->origin + stand).z;
	}
}

inline const Vector *CTsugiBot::GetNoisePosition() const
{
	if (m_noiseTimestamp > 0.0f)
		return &m_noisePosition;

	return nullptr;
}

inline bool CTsugiBot::IsAwareOfEnemyDeath() const
{
	if (GetEnemyDeathTimestamp() == 0.0f)
		return false;

	if (!m_enemy.IsValid())
		return true;

	if (!IsCombatantAlive(m_enemy) && gpGlobals->time - GetEnemyDeathTimestamp() > (1.0f - GetProfile()->GetSkill()))
		return true;

	return false;
}

inline bool CTsugiBot::IsNotMoving() const
{
	const float stillSpeed = 10.0f;
	return pev->velocity.IsLengthLessThan(stillSpeed);
}

class CollectRetreatSpotsFunctor
{
public:
	CollectRetreatSpotsFunctor(CTsugiBot *me, float range)
	{
		m_me = me;
		m_count = 0;
		m_range = range;
	}

	enum { MAX_SPOTS = 256 };

	bool operator()(CNavArea *area)
	{
		// collect all the hiding spots in this area
		for (HidingSpot *const spot : *area->GetHidingSpotList())
		{
			if (m_count >= MAX_SPOTS)
				break;

			// make sure hiding spot is in range
			if (m_range > 0.0f)
			{
				if ((*spot->GetPosition() - m_me->pev->origin).IsLengthGreaterThan(m_range))
					continue;
			}

			// if a Player is using this hiding spot, don't consider it
			if (IsSpotOccupied(m_me->edict(), spot->GetPosition()))
			{
				// player is in hiding spot
				// TODO: Check if player is moving or sitting still
				continue;
			}

			// don't select spot if an enemy can see it
			if (IsVisibleToEnemies(*spot->GetPosition() + Vector(0, 0, HalfHumanHeight)))
				continue;

			// don't select spot if it is closest to an enemy
			edict_t *owner = UTIL_GetClosestPlayer(spot->GetPosition());
			if (owner && !ArePlayersTeammates(m_me->edict(), owner))
				continue;

			m_spot[m_count++] = spot->GetPosition();
		}

		// if we've filled up, stop searching
		if (m_count == MAX_SPOTS)
			return false;

		return true;
	}

	bool IsVisibleToEnemies(const Vector &spot) const
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
			if (!pPlayer || !m_me->IsEnemy(pPlayer))
				continue;

			TraceResult result;
			UTIL_TraceLine(::EyePosition(pPlayer), spot, ignore_monsters, ignore_glass, pPlayer, &result);

			if (result.flFraction == 1.0f)
				return true;
		}

		return false;
	}

	CTsugiBot *m_me;
	float m_range;

	const Vector *m_spot[MAX_SPOTS];
	int m_count;
};

// Functor used with NavAreaBuildPath()
class PathCost
{
public:
	PathCost(CTsugiBot *pBot, RouteType route = SAFEST_ROUTE)
	{
		m_bot = pBot;
		m_route = route;
	}

	float operator()(CNavArea *area, CNavArea *fromArea, const CNavLadder *ladder)
	{
		const float baseDangerFactor = 100.0f;

		// respond to the danger modulated by our aggression (even super-aggressives pay SOME attention to danger)
		float dangerFactor = (1.0f - (0.95f * m_bot->GetProfile()->GetAggression())) * baseDangerFactor;
		int navTeam = NavTeamIndex(m_bot->GetTeam());

		if (!fromArea)
		{
			if (m_route == FASTEST_ROUTE)
				return 0.0f;

			// first area in path, cost is just danger
			return dangerFactor * area->GetDanger(navTeam);
		}
		else if (g_navBuildPathHow == GO_LIFT)
		{
			// riding a lift: skip the ones we gave up on, and pay for the wait
			int liftIndex = TheLifts.GetLinkLift(fromArea, area);
			CLift *lift = TheLifts.GetLift(liftIndex);
			if (!lift || !lift->IsValid() || m_bot->IsLiftAvoided(liftIndex))
				return -1.0f;

			const float liftPenalty = 400.0f;
			return fromArea->GetCostSoFar() + (*area->GetCenter() - *fromArea->GetCenter()).Length() + liftPenalty;
		}
		else if ((fromArea->GetAttributes() & NAV_JUMP) && (area->GetAttributes() & NAV_JUMP))
		{
			// cannot actually walk in jump areas - disallow moving from jump area to jump area
			return -1.0f;
		}
		else
		{
			// compute distance from previous area to this area
			float dist;
			if (ladder)
			{
				// ladders are slow to use
				const float ladderPenalty = 1.0f;
				dist = ladderPenalty * ladder->m_length;
			}
			else
			{
				dist = (*area->GetCenter() - *fromArea->GetCenter()).Length();
			}

			// compute distance travelled along path so far
			float cost = dist + fromArea->GetCostSoFar();

			// shut doors take time to open, and we gave up on some
			float doorCost = m_bot->GetDoorPathCost(fromArea, area);
			if (doorCost < 0.0f)
				return -1.0f;
			cost += doorCost;

			// zombies ignore all path penalties
			if (cv_bot_zombie.value > 0.0f)
				return cost;

			// add cost of "jump down" pain unless we're jumping into water
			if (!area->IsConnected(fromArea, NUM_DIRECTIONS))
			{
				// this is a "jump down" (one way drop) transition - estimate damage we will take to traverse it
				float fallDistance = -fromArea->ComputeHeightChange(area);

				float fallDamage = m_bot->GetApproximateFallDamage(fallDistance);
				if (fallDamage > 0.0f)
				{
					// if the fall would kill us, don't use it
					const float deathFallMargin = 10.0f;
					if (fallDamage + deathFallMargin >= m_bot->pev->health)
						return -1.0f;

					// if we need to get there in a hurry, ignore minor pain
					const float painTolerance = 15.0f * m_bot->GetProfile()->GetAggression() + 10.0f;
					if (m_route != FASTEST_ROUTE || fallDamage > painTolerance)
					{
						// cost is proportional to how much it hurts when we fall
						// 10 points - not a big deal, 50 points - ouch!
						cost += 100.0f * fallDamage * fallDamage;
					}
				}
			}

			// if this is a "crouch" area, add penalty
			if (area->GetAttributes() & NAV_CROUCH)
			{
				// these areas are very slow to move through
				float crouchPenalty = (m_route == FASTEST_ROUTE) ? 20.0f : 5.0f;
				cost += crouchPenalty * dist;
			}

			// if this is a "jump" area, add penalty
			if (area->GetAttributes() & NAV_JUMP)
			{
				// jumping can slow you down
				const float jumpPenalty = 1.0f;
				cost += jumpPenalty * dist;
			}

			if (m_route == SAFEST_ROUTE)
			{
				// add in the danger of this path - danger is per unit length travelled
				cost += dist * dangerFactor * area->GetDanger(navTeam);
			}

			if (!m_bot->IsAttacking() && m_bot->GetTeam() != 0)
			{
				// add in cost of teammates in the way
				// approximate density of teammates based on area
				float size = (area->GetSizeX() + area->GetSizeY()) / 2.0f;

				// degenerate check
				if (size >= 1.0f)
				{
					// cost is proportional to the density of teammates in this area
					const float costPerFriendPerUnit = 50000.0f;
					cost += costPerFriendPerUnit * float(area->GetPlayerCount(m_bot->GetTeam(), m_bot->edict())) / size;
				}
			}

			return cost;
		}

		return 0.0f;
	}

private:
	CTsugiBot *m_bot;
	RouteType m_route;
};

class FollowTargetCollector
{
public:
	FollowTargetCollector(edict_t *pPlayer)
	{
		m_player = pPlayer;
		m_forward.x = pPlayer->v.velocity.x;
		m_forward.y = pPlayer->v.velocity.y;

		float speed = m_forward.NormalizeInPlace();

		const float walkSpeed = 100.0f;
		if (speed < walkSpeed)
		{
			m_cutoff.x = pPlayer->v.origin.x;
			m_cutoff.y = pPlayer->v.origin.y;

			m_forward.x = 0.0f;
			m_forward.y = 0.0f;
		}
		else
		{
			const float k = 1.5f;
			float trimSpeed = (speed < 200.0f) ? speed : 200.0f;

			m_cutoff.x = pPlayer->v.origin.x + k * trimSpeed * m_forward.x;
			m_cutoff.y = pPlayer->v.origin.y + k * trimSpeed * m_forward.y;
		}

		m_targetAreaCount = 0;
	}

	enum { MAX_TARGET_AREAS = 128 };

	bool operator()(CNavArea *area)
	{
		if (m_targetAreaCount >= MAX_TARGET_AREAS)
			return false;

		// only use two-way connections
		if (!area->GetParent() || area->IsConnected(area->GetParent(), NUM_DIRECTIONS))
		{
			if (m_forward.IsZero())
			{
				m_targetArea[m_targetAreaCount++] = area;
			}
			else
			{
				// collect areas in the direction of the player's forward motion
				Vector2D to(((*area->GetCenter()).x - m_cutoff.x), (*area->GetCenter()).y - m_cutoff.y);
				to.NormalizeInPlace();

				if (DotProduct(to, m_forward) > 0.7071f)
				{
					m_targetArea[m_targetAreaCount++] = area;
				}
			}
		}

		return (m_targetAreaCount < MAX_TARGET_AREAS);
	}

	edict_t *m_player;
	Vector2D m_forward;
	Vector2D m_cutoff;

	CNavArea *m_targetArea[MAX_TARGET_AREAS];
	int m_targetAreaCount;
};

int GetBotFollowCount(edict_t *pLeader);
const Vector *FindNearbyRetreatSpot(CTsugiBot *me, float maxRange);
float StayOnLadderLine(CTsugiBot *me, const CNavLadder *ladder);
