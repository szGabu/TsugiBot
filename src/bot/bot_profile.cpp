// bot_profile.cpp - bot personalities.
// Ported from ReGameDLL_CS game_shared/bot/bot_profile.cpp.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/bot.h"
#include "bot/bot_profile.h"

BotProfileManager *TheBotProfiles = nullptr;

const char *BotDifficultyName[] = { "EASY", "NORMAL", "HARD", "EXPERT", nullptr };

// ---------------------------------------------------------------------------
// Tokenizer (same rules as the engine's COM_Parse: whitespace separated,
// "quoted strings", // comments, and '=' as a token of its own)
// ---------------------------------------------------------------------------
static char s_token[256];

static char *ParseToken(char *data)
{
	s_token[0] = '\0';
	if (!data)
		return nullptr;

	// skip whitespace and comments
	while (true)
	{
		while (*data && (unsigned char)*data <= ' ')
			data++;

		if (!*data)
			return nullptr;

		if (data[0] == '/' && data[1] == '/')
		{
			while (*data && *data != '\n')
				data++;
			continue;
		}

		break;
	}

	int len = 0;
	if (*data == '"')
	{
		data++;
		while (*data && *data != '"')
		{
			if (len < (int)sizeof(s_token) - 1)
				s_token[len++] = *data;
			data++;
		}

		if (*data == '"')
			data++;
	}
	else if (*data == '=')
	{
		s_token[len++] = *data++;
	}
	else
	{
		while (*data && (unsigned char)*data > ' ' && *data != '=')
		{
			if (len < (int)sizeof(s_token) - 1)
				s_token[len++] = *data;
			data++;
		}
	}

	s_token[len] = '\0';
	return data;
}

// TopColor / BottomColor: 0-255, or "random" for a new color every time
static int ParseColor(const char *token)
{
	if (!isdigit((unsigned char)token[0]))
		return -1;

	return Q_clamp(Q_atoi(token), 0, 255);
}

// ---------------------------------------------------------------------------
// BotProfile
// ---------------------------------------------------------------------------
void BotProfile::Inherit(const BotProfile *parent, const BotProfile *baseline)
{
	if (parent->m_aggression != baseline->m_aggression)
		m_aggression = parent->m_aggression;

	if (parent->m_skill != baseline->m_skill)
		m_skill = parent->m_skill;

	if (parent->m_teamwork != baseline->m_teamwork)
		m_teamwork = parent->m_teamwork;

	if (parent->m_weaponPreferenceCount != baseline->m_weaponPreferenceCount)
	{
		m_weaponPreferenceCount = parent->m_weaponPreferenceCount;
		for (int i = 0; i < parent->m_weaponPreferenceCount; i++)
			Q_strlcpy(m_weaponPreference[i], parent->m_weaponPreference[i]);
	}

	if (Q_strcmp(parent->m_model, baseline->m_model))
		Q_strlcpy(m_model, parent->m_model);

	if (parent->m_topColor != baseline->m_topColor)
		m_topColor = parent->m_topColor;

	if (parent->m_bottomColor != baseline->m_bottomColor)
		m_bottomColor = parent->m_bottomColor;

	if (parent->m_difficultyFlags != baseline->m_difficultyFlags)
		m_difficultyFlags = parent->m_difficultyFlags;

	if (parent->m_reactionTime != baseline->m_reactionTime)
		m_reactionTime = parent->m_reactionTime;

	if (parent->m_attackDelay != baseline->m_attackDelay)
		m_attackDelay = parent->m_attackDelay;
}

// ---------------------------------------------------------------------------
// BotProfileManager
// ---------------------------------------------------------------------------
BotProfileManager::~BotProfileManager()
{
	Reset();
}

void BotProfileManager::Reset()
{
	for (BotProfile *profile : m_profileList)
		delete profile;

	m_profileList.clear();
}

void BotProfileManager::Init(const char *filename)
{
	Reset();

	int dataLength = 0;
	char *dataPointer = (char *)LOAD_FILE_FOR_ME(const_cast<char *>(filename), &dataLength);

	if (dataPointer)
	{
		// the engine's buffer is not guaranteed to be NUL terminated
		char *copy = new char[dataLength + 1];
		memcpy(copy, dataPointer, dataLength);
		copy[dataLength] = '\0';
		FREE_FILE(dataPointer);

		if (!Parse(copy, filename))
			Reset();

		delete[] copy;
	}

	if (m_profileList.empty())
	{
		if (dataPointer)
			CONSOLE_ECHO("[TSUGIBOT] '%s' has no usable profiles, using the built-in roster.\n", filename);

		BuildDefaultRoster();
	}
	else
	{
		CONSOLE_ECHO("[TSUGIBOT] Loaded %d bot profiles from '%s'.\n", (int)m_profileList.size(), filename);
	}
}

bool BotProfileManager::Parse(char *dataFile, const char *filename)
{
	// keep list of templates used for inheritance
	BotProfileList templateList;
	BotProfile defaultProfile;
	bool ok = true;

	// Parse the BotProfile.db into BotProfile instances
	while (ok)
	{
		dataFile = ParseToken(dataFile);
		if (!dataFile)
			break;

		char header[256];
		Q_strlcpy(header, s_token);

		bool isDefault = (!Q_stricmp(header, "Default"));
		bool isTemplate = (!Q_stricmp(header, "Template"));

		// encountered a new profile
		BotProfile *profile;
		if (isDefault)
		{
			profile = &defaultProfile;
		}
		else
		{
			profile = new BotProfile;

			// always inherit from Default
			*profile = defaultProfile;
		}

		// do inheritance in order of appearance
		if (!isTemplate && !isDefault)
		{
			char *token = header;

			// template names are separated by "+"
			while (true)
			{
				char *c = Q_strchr(token, '+');
				if (c)
					*c = '\0';

				// find the given template name
				const BotProfile *inherit = nullptr;
				for (BotProfile *templates : templateList)
				{
					if (!Q_stricmp(templates->GetName(), token))
					{
						inherit = templates;
						break;
					}
				}

				if (!inherit)
				{
					CONSOLE_ECHO("Error parsing '%s' - invalid template reference '%s'\n", filename, token);
					ok = false;
					break;
				}

				// inherit the data
				profile->Inherit(inherit, &defaultProfile);

				if (!c)
					break;

				token = c + 1;
			}

			if (!ok)
			{
				delete profile;
				break;
			}
		}

		// get name of this profile
		if (!isDefault)
		{
			dataFile = ParseToken(dataFile);
			if (!dataFile)
			{
				CONSOLE_ECHO("Error parsing '%s' - expected name\n", filename);
				delete profile;
				ok = false;
				break;
			}

			Q_strlcpy(profile->m_name, s_token);
		}

		// read attributes for this profile
		bool isFirstWeaponPref = true;
		while (true)
		{
			// get next token
			dataFile = ParseToken(dataFile);
			if (!dataFile)
			{
				CONSOLE_ECHO("Error parsing %s - expected 'End'\n", filename);
				ok = false;
				break;
			}

			// check for End delimiter
			if (!Q_stricmp(s_token, "End"))
				break;

			// found attribute name - keep it
			char attributeName[64];
			Q_strlcpy(attributeName, s_token);

			// eat '='
			dataFile = ParseToken(dataFile);
			if (!dataFile || Q_strcmp(s_token, "="))
			{
				CONSOLE_ECHO("Error parsing %s - expected '='\n", filename);
				ok = false;
				break;
			}

			// get attribute value
			dataFile = ParseToken(dataFile);
			if (!dataFile)
			{
				CONSOLE_ECHO("Error parsing %s - expected attribute value\n", filename);
				ok = false;
				break;
			}

			char *token = s_token;

			// store value in appropriate attribute
			if (!Q_stricmp("Aggression", attributeName))
			{
				profile->m_aggression = Q_atof(token) / 100.0f;
			}
			else if (!Q_stricmp("Skill", attributeName))
			{
				profile->m_skill = Q_atof(token) / 100.0f;
			}
			else if (!Q_stricmp("Model", attributeName) || !Q_stricmp("Skin", attributeName))
			{
				// "Skin" is the older name of this attribute
				Q_strlcpy(profile->m_model, token);
			}
			else if (!Q_stricmp("TopColor", attributeName))
			{
				profile->m_topColor = ParseColor(token);
			}
			else if (!Q_stricmp("BottomColor", attributeName))
			{
				profile->m_bottomColor = ParseColor(token);
			}
			else if (!Q_stricmp("Teamwork", attributeName))
			{
				profile->m_teamwork = Q_atof(token) / 100.0f;
			}
			else if (!Q_stricmp("WeaponPreference", attributeName))
			{
				// weapon preferences override parent prefs
				if (isFirstWeaponPref)
				{
					isFirstWeaponPref = false;
					profile->m_weaponPreferenceCount = 0;
				}

				if (!Q_stricmp(token, "none"))
				{
					profile->m_weaponPreferenceCount = 0;
				}
				else if (profile->m_weaponPreferenceCount < BotProfile::MAX_WEAPON_PREFS)
				{
					char *pref = profile->m_weaponPreference[profile->m_weaponPreferenceCount++];

					// accept "shotgun" as well as "weapon_shotgun"
					if (Q_strnicmp(token, "weapon_", 7))
						Q_snprintf(pref, 32, "weapon_%s", token);
					else
						Q_strlcpy(pref, token, 32);
				}
			}
			else if (!Q_stricmp("ReactionTime", attributeName))
			{
				profile->m_reactionTime = Q_atof(token);

				// subtract off latency due to "think" update rate.
				profile->m_reactionTime -= g_flBotFullThinkInterval;
			}
			else if (!Q_stricmp("AttackDelay", attributeName))
			{
				profile->m_attackDelay = Q_atof(token);
			}
			else if (!Q_stricmp("Difficulty", attributeName))
			{
				// override inheritance
				profile->m_difficultyFlags = 0;

				// parse bit flags
				while (true)
				{
					char *c = Q_strchr(token, '+');
					if (c)
						*c = '\0';

					for (int i = 0; i < NUM_DIFFICULTY_LEVELS; i++)
					{
						if (!Q_stricmp(BotDifficultyName[i], token))
							profile->m_difficultyFlags |= (1 << i);
					}

					if (!c)
						break;

					token = c + 1;
				}
			}
			else if (!Q_stricmp("Cost", attributeName) || !Q_stricmp("VoicePitch", attributeName) ||
				!Q_stricmp("VoiceBank", attributeName) || !Q_stricmp("Team", attributeName))
			{
				// CS-only attributes: accepted so CS profile files still load
			}
			else
			{
				CONSOLE_ECHO("Error parsing %s - unknown attribute '%s'\n", filename, attributeName);
			}
		}

		if (!ok)
		{
			if (!isDefault)
				delete profile;
			break;
		}

		if (!isDefault)
		{
			if (isTemplate)
			{
				// add to template list
				templateList.push_back(profile);
			}
			else
			{
				// add profile to the master list
				m_profileList.push_back(profile);
			}
		}
	}

	// free the templates
	for (BotProfile *templates : templateList)
		delete templates;

	templateList.clear();
	return ok;
}

// Built-in roster: used when no BotProfile.db is installed.
void BotProfileManager::BuildDefaultRoster()
{
	static const char *s_names[] =
	{
		"Alder", "Birch", "Cedar", "Dune", "Ember", "Flint", "Grove", "Hollow",
		"Iron", "Jasper", "Kestrel", "Lark", "Moss", "Nettle", "Onyx", "Pike",
		"Quarry", "Rook", "Slate", "Thorn", "Umber", "Vale", "Wren", "Yarrow",
		"Ash", "Basalt", "Cinder", "Drift", "Fern", "Gale", "Heath", "Larch",
	};

	static const float s_skill[NUM_DIFFICULTY_LEVELS] = { 0.15f, 0.45f, 0.75f, 1.0f };
	static const float s_reaction[NUM_DIFFICULTY_LEVELS] = { 0.6f, 0.4f, 0.25f, 0.15f };
	static const float s_attackDelay[NUM_DIFFICULTY_LEVELS] = { 0.6f, 0.3f, 0.1f, 0.0f };

	for (unsigned int i = 0; i < ARRAYSIZE(s_names); i++)
	{
		BotProfile *profile = new BotProfile;
		int diff = i % NUM_DIFFICULTY_LEVELS;

		Q_strlcpy(profile->m_name, s_names[i]);
		profile->m_skill = Q_clamp(s_skill[diff] + RANDOM_FLOAT(-0.1f, 0.1f), 0.0f, 1.0f);
		profile->m_aggression = RANDOM_FLOAT(0.3f, 0.9f);
		profile->m_teamwork = RANDOM_FLOAT(0.4f, 0.9f);
		profile->m_reactionTime = s_reaction[diff] - g_flBotFullThinkInterval;
		profile->m_attackDelay = s_attackDelay[diff];

		// usable one level above and below its own difficulty too
		profile->m_difficultyFlags = (1 << diff);
		if (diff > 0)
			profile->m_difficultyFlags |= (1 << (diff - 1));
		if (diff < NUM_DIFFICULTY_LEVELS - 1)
			profile->m_difficultyFlags |= (1 << (diff + 1));

		m_profileList.push_back(profile);
	}
}

const BotProfile *BotProfileManager::GetProfile(const char *name) const
{
	for (BotProfile *profile : m_profileList)
	{
		if (!Q_stricmp(name, profile->GetName()))
			return profile;
	}

	return nullptr;
}

// Return random unused profile that matches the given difficulty level
const BotProfile *BotProfileManager::GetRandomProfile(BotDifficultyType difficulty) const
{
	// count up valid profiles
	int validCount = 0;
	for (BotProfile *profile : m_profileList)
	{
		if (profile->IsDifficulty(difficulty) && !UTIL_IsNameTaken(profile->GetName()))
			validCount++;
	}

	if (validCount == 0)
		return nullptr;

	// select one at random
	int which = RANDOM_LONG(0, validCount - 1);
	for (BotProfile *profile : m_profileList)
	{
		if (profile->IsDifficulty(difficulty) && !UTIL_IsNameTaken(profile->GetName()))
		{
			if (which-- == 0)
				return profile;
		}
	}

	return nullptr;
}

const BotProfile *BotProfileManager::GetGenericProfile(BotDifficultyType difficulty)
{
	static const float s_skill[NUM_DIFFICULTY_LEVELS] = { 0.15f, 0.45f, 0.75f, 1.0f };
	static const float s_reaction[NUM_DIFFICULTY_LEVELS] = { 0.6f, 0.4f, 0.25f, 0.15f };

	BotProfile *profile = &m_generic[difficulty];
	Q_strlcpy(profile->m_name, "Bot");
	profile->m_skill = s_skill[difficulty];
	profile->m_aggression = 0.6f;
	profile->m_teamwork = 0.7f;
	profile->m_reactionTime = s_reaction[difficulty] - g_flBotFullThinkInterval;
	profile->m_difficultyFlags = (1 << difficulty);
	return profile;
}
