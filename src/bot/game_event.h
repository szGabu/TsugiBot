// game_event.h - events the bots react to.
// Trimmed from ReGameDLL_CS game_shared/GameEvent.h: scenario, radio and
// tutor events are gone. The plugin synthesizes these from engine hooks
// (sounds, client events, user messages, per-frame player state).

#pragma once

enum GameEventType
{
	EVENT_INVALID = 0,
	EVENT_WEAPON_FIRED,					// a player fired (1 = attacker)
	EVENT_WEAPON_FIRED_ON_EMPTY,		// a player dry-fired (1 = attacker)
	EVENT_WEAPON_RELOADED,				// a player reloads (1 = reloader)
	EVENT_HE_GRENADE_EXPLODED,			// an explosion (1 = owner or NULL, 2 = explosion entity)
	EVENT_GRENADE_BOUNCED,				// a grenade bounced (1 = owner)
	EVENT_BEING_SHOT_AT,
	EVENT_PLAYER_FOOTSTEP,				// a player is running (1 = runner)
	EVENT_PLAYER_JUMPED,				// a player jumped (1 = jumper)
	EVENT_PLAYER_DIED,					// a player died (1 = victim, 2 = killer or NULL)
	EVENT_PLAYER_LANDED_FROM_HEIGHT,	// a player fell and got hurt (1 = player)
	EVENT_PLAYER_TOOK_DAMAGE,			// a player was hurt (1 = victim, 2 = attacker or NULL)
	EVENT_DOOR,							// a door moves (1 = door)
	EVENT_BREAK_GLASS,					// something broke (1 = breakable)
	EVENT_BREAK_WOOD,
	EVENT_BREAK_METAL,
	EVENT_BREAK_FLESH,
	EVENT_BREAK_CONCRETE,
	EVENT_PLAYER_SPAWNED,				// a player spawned (1 = player)
	EVENT_WEAPON_ZOOMED,
	EVENT_MONSTER_FIRED,				// a monster attacked: gunfire, spit, ... (1 = monster)
	EVENT_MONSTER_NOISE,				// a monster made some other noise (1 = monster)

	NUM_GAME_EVENTS,
};

extern const char *GameEventName[NUM_GAME_EVENTS + 1];

// Determine if this event is audible, and if so, return its audible range and priority
bool IsGameEventAudible(GameEventType event, edict_t *pEntity, edict_t *pOther, float *range, PriorityType *priority, bool *isHostile);
