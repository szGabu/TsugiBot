// bot_util.h - helpers shared by the nav mesh and the bots.
// Ported from ReGameDLL_CS game_shared/bot/bot_util.h, with CBasePlayer
// replaced by edict_t and team logic made mod-agnostic.

#pragma once

#define RAD_TO_DEG(deg) ((deg) * 180.0 / M_PI)
#define DEG_TO_RAD(rad) ((rad) * M_PI / 180.0)

class BotProfile;

enum PriorityType
{
	PRIORITY_LOW, PRIORITY_MEDIUM, PRIORITY_HIGH, PRIORITY_UNINTERRUPTABLE
};

// Simple class for tracking intervals of game time
class IntervalTimer
{
public:
	IntervalTimer()   { m_timestamp = -1.0f; }
	void Reset()      { m_timestamp = gpGlobals->time; }
	void Start()      { m_timestamp = gpGlobals->time; }
	void Invalidate() { m_timestamp = -1.0f; }

	bool HasStarted() const { return (m_timestamp > 0.0f); }

	// if not started, elapsed time is very large
	float GetElapsedTime()             const { return (HasStarted()) ? (gpGlobals->time - m_timestamp) : 99999.9f; }
	bool IsLessThen(float duration)    const { return (gpGlobals->time - m_timestamp < duration) ? true : false; }
	bool IsGreaterThen(float duration) const { return (gpGlobals->time - m_timestamp > duration) ? true : false; }

private:
	float m_timestamp;
};

// Simple class for counting down a short interval of time
class CountdownTimer
{
public:
	CountdownTimer() { m_timestamp = -1.0f; m_duration = 0.0f; }
	void Reset() { m_timestamp = gpGlobals->time + m_duration; }

	void Start(float duration) { m_timestamp = gpGlobals->time + duration; m_duration = duration; }
	bool HasStarted() const { return (m_timestamp > 0.0f); }

	void Invalidate() { m_timestamp = -1.0f; }
	bool IsElapsed() const { return (gpGlobals->time > m_timestamp); }
	float GetRemainingTime() const { return m_timestamp - gpGlobals->time; }

private:
	float m_duration;
	float m_timestamp;
};

// Given two line segments: startA to endA, and startB to endB, return true if they intesect
// and put the intersection point in "result".
// Note that this computes the intersection of the 2D (x,y) projection of the line segments.
inline bool IsIntersecting2D(const Vector &startA, const Vector &endA, const Vector &startB, const Vector &endB, Vector *result = nullptr)
{
	float denom = (endA.x - startA.x) * (endB.y - startB.y) - (endA.y - startA.y) * (endB.x - startB.x);
	if (denom == 0.0f)
	{
		// parallel
		return false;
	}

	float numS = (startA.y - startB.y) * (endB.x - startB.x) - (startA.x - startB.x) * (endB.y - startB.y);
	if (numS == 0.0f)
	{
		// coincident
		return true;
	}

	float numT = (startA.y - startB.y) * (endA.x - startA.x) - (startA.x - startB.x) * (endA.y - startA.y);
	float s = numS / denom;
	if (s < 0.0f || s > 1.0f)
	{
		// intersection is not within line segment of startA to endA
		return false;
	}

	float t = numT / denom;
	if (t < 0.0f || t > 1.0f)
	{
		// intersection is not within line segment of startB to endB
		return false;
	}

	// compute intesection point
	if (result)
		*result = startA + s * (endA - startA);

	return true;
}

// Iterate over all connected players in the game, invoking functor on each.
// If functor returns false, stop iteration and return false.
template <typename Functor>
bool ForEachPlayer(Functor &func)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer)
			continue;

		if (func(pPlayer) == false)
			return false;
	}

	return true;
}

// The nav mesh keeps a few per-team values (cleared / danger timestamps).
// Teams in HL mods are arbitrary, so they are folded into a small table.
// Free-for-all players (team 0) all share slot 0.
enum { MAX_NAV_TEAMS = 4 };
inline int NavTeamIndex(int team) { return (team < 0 ? -team : team) % MAX_NAV_TEAMS; }

int UTIL_ClientsInGame();
int UTIL_HumansInGame(bool ignoreSpectators = false);
int UTIL_BotsInGame();
bool UTIL_IsNameTaken(const char *name, bool ignoreHumans = false);
edict_t *UTIL_GetClosestPlayer(const Vector *pos, float *distance = nullptr);
edict_t *UTIL_GetClosestPlayer(const Vector *pos, int team, float *distance = nullptr);
bool UTIL_IsVisibleToTeam(const Vector &spot, int team, float maxRange = -1.0f);

void InitBotTrig();
float BotCOS(float angle);
float BotSIN(float angle);

void HintMessageToAllPlayers(const char *message);




