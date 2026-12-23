// player_teams.h - which team each player is on, for any Half-Life mod.
//
// Mods keep their teams in different places, so the first of these that
// names a team for the player is used:
//   * the TeamInfo user message, which feeds the scoreboard: the team's name
//   * pev->team
//   * the "team" or "model" userinfo key (Half-Life teamplay picks teams by
//     model), only when mp_teamplay is on
//
// Whether those teams mean anything depends on the game:
//   * co-op: every player is on the same side
//   * mp_teamplay on, or a tactical game: they do
//   * otherwise it may be a free for all whose scoreboard still groups
//     players, so teams only count once two of them are in play, and a team
//     named after the player's own model never does

#pragma once

// The game sent a TeamInfo message. An empty name clears the player's team.
// 'broadcast' is false when only one client was told.
void PlayerTeams_OnTeamInfo(int playerIndex, const char *teamName, bool broadcast);

void PlayerTeams_ClientDisconnect(int playerIndex);
void PlayerTeams_Reset();	// the map is ending: forget every team

// GetPlayerTeam() and ArePlayersTeammates() are declared in tsugibot_common.h
