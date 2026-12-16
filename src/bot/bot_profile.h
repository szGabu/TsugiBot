// bot_profile.h - bot personalities.
// Ported from ReGameDLL_CS game_shared/bot/bot_profile.h. Same BotProfile.db
// format (Default / Template / named entries with "+" inheritance), but
// weapon preferences are weapon classnames and models are player model names,
// since those vary from mod to mod.

#pragma once

#include "bot/bot_constants.h"

class BotProfile
{
public:
	BotProfile()
	{
		m_name[0] = '\0';
		m_aggression = 0.0f;
		m_skill = 0.0f;
		m_teamwork = 0.0f;
		m_weaponPreferenceCount = 0;
		m_model[0] = '\0';
		m_topColor = -1;
		m_bottomColor = -1;
		m_difficultyFlags = 0;
		m_reactionTime = 0.3f;
		m_attackDelay = 0.0f;
	}

	const char *GetName() const { return m_name; }
	float GetAggression() const { return m_aggression; }
	float GetSkill()      const { return m_skill; }
	float GetTeamwork()   const { return m_teamwork; }

	const char *GetWeaponPreference(int i) const { return m_weaponPreference[i]; }
	int GetWeaponPreferenceCount() const { return m_weaponPreferenceCount; }

	const char *GetModel() const { return m_model; }	// player model, "" = pick one at random
	int GetTopColor() const    { return m_topColor; }	// 0-255, -1 = pick one at random
	int GetBottomColor() const { return m_bottomColor; }

	bool IsDifficulty(BotDifficultyType diff) const { return (m_difficultyFlags & (1 << diff)) ? true : false; }
	float GetReactionTime() const { return m_reactionTime; }
	float GetAttackDelay()  const { return m_attackDelay; }

private:
	friend class BotProfileManager;

	void Inherit(const BotProfile *parent, const BotProfile *baseline);

	char m_name[32];
	float m_aggression;			// percentage: 0 = coward, 1 = berserker
	float m_skill;				// percentage: 0 = terrible, 1 = expert
	float m_teamwork;			// percentage: 0 = rogue, 1 = complete obeyance to team, lots of comm

	enum { MAX_WEAPON_PREFS = 16 };
	char m_weaponPreference[MAX_WEAPON_PREFS][32];
	int m_weaponPreferenceCount;

	char m_model[32];
	int m_topColor;
	int m_bottomColor;
	unsigned char m_difficultyFlags;	// bits set correspond to difficulty levels this is valid for
	float m_reactionTime;				// our reaction time in seconds
	float m_attackDelay;				// time in seconds from when we notice an enemy to when we open fire
};

typedef std::list<BotProfile *> BotProfileList;

class BotProfileManager
{
public:
	BotProfileManager() {}
	~BotProfileManager();

	void Init(const char *filename);	// load the database, or build the built-in roster if it's missing
	void Reset();

	const BotProfile *GetProfile(const char *name) const;
	const BotProfileList *GetProfileList() const { return &m_profileList; }
	const BotProfile *GetRandomProfile(BotDifficultyType difficulty) const;

	// an unnamed profile for the given difficulty, used once the roster runs out
	const BotProfile *GetGenericProfile(BotDifficultyType difficulty);

private:
	bool Parse(char *data, const char *filename);
	void BuildDefaultRoster();

	BotProfileList m_profileList;
	BotProfile m_generic[NUM_DIFFICULTY_LEVELS];
};

extern BotProfileManager *TheBotProfiles;
extern const char *BotDifficultyName[];
