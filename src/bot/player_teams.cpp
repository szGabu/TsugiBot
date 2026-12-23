// player_teams.cpp - see player_teams.h

#include "tsugibot_common.h"
#include "bot/game_kind.h"
#include "bot/player_teams.h"

enum { MAX_TEAM_PLAYERS = 32, MAX_TEAM_NAMES = 32 };

// the one team of a co-op game
static const int COOP_TEAM = 1;

// named teams are numbered from here, clear of any pev->team
static const int FIRST_NAMED_TEAM = 1000;

static char s_teamInfo[MAX_TEAM_PLAYERS + 1][32];	// last TeamInfo of each player
static char s_teamNames[MAX_TEAM_NAMES][32];
static int s_teamNameCount = 0;

static bool s_teamsInPlay = false;		// two teams were seen playing on this map
static float s_teamsCheckTime = -1.0f;	// when that was last checked

void PlayerTeams_OnTeamInfo(int playerIndex, const char *teamName, bool broadcast)
{
	if (playerIndex < 1 || playerIndex > MAX_TEAM_PLAYERS || !teamName)
		return;

	// Changes are broadcast. A message to a single client only brings it up to
	// date, or is a plugin faking a team to color its chat text.
	if (!broadcast && s_teamInfo[playerIndex][0])
		return;

	Q_strlcpy(s_teamInfo[playerIndex], teamName, sizeof(s_teamInfo[0]));
}

void PlayerTeams_ClientDisconnect(int playerIndex)
{
	if (playerIndex >= 1 && playerIndex <= MAX_TEAM_PLAYERS)
		s_teamInfo[playerIndex][0] = '\0';
}

void PlayerTeams_Reset()
{
	memset(s_teamInfo, 0, sizeof(s_teamInfo));
	s_teamNameCount = 0;
	s_teamsInPlay = false;
	s_teamsCheckTime = -1.0f;
}

static int TeamNameToNumber(const char *name)
{
	if (!name || !name[0])
		return 0;

	for (int i = 0; i < s_teamNameCount; i++)
	{
		if (!Q_stricmp(s_teamNames[i], name))
			return FIRST_NAMED_TEAM + i;
	}

	if (s_teamNameCount >= MAX_TEAM_NAMES)
		return 0;

	Q_strlcpy(s_teamNames[s_teamNameCount], name, sizeof(s_teamNames[0]));
	return FIRST_NAMED_TEAM + s_teamNameCount++;
}

// names the scoreboard gives players who aren't playing
static bool IsNoTeamName(const char *name)
{
	static const char *const s_names[] = { "UNASSIGNED", "SPECTATOR", "SPECTATORS" };

	for (const char *noTeam : s_names)
	{
		if (!Q_stricmp(name, noTeam))
			return true;
	}

	return false;
}

static const char *GetUserInfo(const edict_t *pPlayer, const char *key)
{
	char *infobuffer = GET_INFOKEYBUFFER(const_cast<edict_t *>(pPlayer));
	const char *value = INFOKEY_VALUE(infobuffer, (char *)key);
	return value ? value : "";
}

static bool IsTeamplayOn()
{
	static cvar_t *s_teamplay = nullptr;
	if (!s_teamplay)
		s_teamplay = CVAR_GET_POINTER("mp_teamplay");

	return s_teamplay && s_teamplay->value > 0.0f;
}

// The team the game itself reports for a player, 0 if none.
// 'trusted' is false when this may be a free for all.
static int GetReportedTeam(const edict_t *pPlayer, bool trusted)
{
	int index = ENTINDEX(const_cast<edict_t *>(pPlayer));
	const char *name = (index >= 1 && index <= MAX_TEAM_PLAYERS) ? s_teamInfo[index] : "";

	if (name[0])
	{
		if (IsNoTeamName(name))
			return 0;

		// some games fill the scoreboard's team with the model in free for all
		if (trusted || Q_stricmp(name, GetUserInfo(pPlayer, "model")))
			return TeamNameToNumber(name);
	}

	return pPlayer->v.team;
}

// Have two different teams been seen playing? Remembered for the rest of the
// map, so a side that is left empty doesn't turn the others on each other.
static bool AreTeamsInPlay()
{
	if (s_teamsInPlay || s_teamsCheckTime == gpGlobals->time)
		return s_teamsInPlay;

	s_teamsCheckTime = gpGlobals->time;

	int firstTeam = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || !IsPlayerAlive(pPlayer))
			continue;

		int team = GetReportedTeam(pPlayer, false);
		if (team == 0 || team == firstTeam)
			continue;

		if (firstTeam != 0)
		{
			s_teamsInPlay = true;
			CONSOLE_ECHO("[TSUGIBOT] Players are on different teams: bots play as a team.\n");
			break;
		}

		firstTeam = team;
	}

	return s_teamsInPlay;
}

int GetPlayerTeam(const edict_t *pPlayer)
{
	if (!pPlayer)
		return 0;

	// gpGlobals->coop is the engine's "coop" cvar
	if (GetGameKind() == GAMEKIND_COOP || gpGlobals->coop != 0.0f)
		return COOP_TEAM;

	bool teamplay = IsTeamplayOn();
	if (!teamplay && GetGameKind() != GAMEKIND_TACTICAL)
		return AreTeamsInPlay() ? GetReportedTeam(pPlayer, false) : 0;

	int team = GetReportedTeam(pPlayer, true);
	if (team != 0 || !teamplay)
		return team;

	// Half-Life teamplay, before the game has announced the player's team
	const char *name = GetUserInfo(pPlayer, "team");
	if (!name[0])
		name = GetUserInfo(pPlayer, "model");

	return IsNoTeamName(name) ? 0 : TeamNameToNumber(name);
}

bool ArePlayersTeammates(const edict_t *a, const edict_t *b)
{
	if (a == b)
		return true;

	int teamA = GetPlayerTeam(a);
	if (teamA == 0)
		return false;

	return teamA == GetPlayerTeam(b);
}
