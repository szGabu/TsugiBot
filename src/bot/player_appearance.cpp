// player_appearance.cpp - player model and colors for new bots.

#include "tsugibot_common.h"
#include "bot/bot_profile.h"
#include "bot/player_appearance.h"

#include <string>
#include <sys/stat.h>

#ifndef _WIN32
#include <dirent.h>
#endif

static bool s_scanned = false;
static bool s_modelsAllowed = true;
static std::vector<std::string> s_models;

// ---------------------------------------------------------------------------
// liblist.gam
// ---------------------------------------------------------------------------

// read one key or value: a "quoted string" or a bare word, on the current line
static const char *ReadLiblistToken(const char *p, char *out, size_t outSize)
{
	while (*p == ' ' || *p == '\t')
		p++;

	size_t n = 0;
	if (*p == '"')
	{
		p++;
		while (*p && *p != '"' && *p != '\n')
		{
			if (n + 1 < outSize)
				out[n++] = *p;
			p++;
		}

		if (*p == '"')
			p++;
	}
	else
	{
		while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n')
		{
			if (n + 1 < outSize)
				out[n++] = *p;
			p++;
		}
	}

	out[n] = '\0';
	return p;
}

static void ReadLiblist(char *fallbackDir, size_t fallbackSize)
{
	s_modelsAllowed = true;
	Q_strlcpy(fallbackDir, "valve", fallbackSize);

	int length = 0;
	byte *data = LOAD_FILE_FOR_ME((char *)"liblist.gam", &length);
	if (!data)
		return;

	std::string text((const char *)data, length);
	FREE_FILE(data);

	const char *p = text.c_str();
	while (*p)
	{
		char key[64], value[256];
		p = ReadLiblistToken(p, key, sizeof(key));
		p = ReadLiblistToken(p, value, sizeof(value));

		if (key[0] != '/')
		{
			if (!Q_stricmp(key, "nomodels"))
				s_modelsAllowed = (Q_atoi(value) == 0);
			else if (!Q_stricmp(key, "fallback_dir") && value[0])
				Q_strlcpy(fallbackDir, value, fallbackSize);
		}

		// next line
		while (*p && *p != '\n')
			p++;
		if (*p)
			p++;
	}
}

// ---------------------------------------------------------------------------
// models/player
// ---------------------------------------------------------------------------

static bool FileExists(const std::string &path)
{
	struct stat st;
	return stat(path.c_str(), &st) == 0 && (st.st_mode & S_IFREG);
}

// a usable userinfo value: short, and free of the infostring delimiters
static bool IsValidModelName(const char *name)
{
	size_t len = Q_strlen(name);
	if (len == 0 || len > 31 || name[0] == '.')
		return false;

	for (const char *c = name; *c; c++)
	{
		if (*c == '\\' || *c == '"' || *c == ';' || *c <= ' ')
			return false;
	}

	return true;
}

static void AddModel(const char *name)
{
	for (const std::string &m : s_models)
	{
		if (!Q_stricmp(m.c_str(), name))
			return;
	}

	s_models.push_back(name);
}

// add every <dir>/models/player/<name>/<name>.mdl
static void ScanModelDir(const std::string &dir)
{
	std::string base = dir + "/models/player";

#ifdef _WIN32
	WIN32_FIND_DATAA fd;
	HANDLE h = FindFirstFileA((base + "/*").c_str(), &fd);
	if (h == INVALID_HANDLE_VALUE)
		return;

	do
	{
		const char *name = fd.cFileName;
		if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && IsValidModelName(name)
			&& FileExists(base + "/" + name + "/" + name + ".mdl"))
			AddModel(name);
	}
	while (FindNextFileA(h, &fd));

	FindClose(h);
#else
	DIR *d = opendir(base.c_str());
	if (!d)
		return;

	while (struct dirent *ent = readdir(d))
	{
		const char *name = ent->d_name;
		if (IsValidModelName(name) && FileExists(base + "/" + name + "/" + name + ".mdl"))
			AddModel(name);
	}

	closedir(d);
#endif
}

static void Scan()
{
	s_scanned = true;
	s_models.clear();

	char fallback[64];
	ReadLiblist(fallback, sizeof(fallback));

	if (!s_modelsAllowed)
	{
		CONSOLE_ECHO("[TSUGIBOT] liblist.gam sets \"nomodels\": bots keep the game's player model and colors.\n");
		return;
	}

	char gd[256] = {};
	GET_GAME_DIR(gd);

	// some engines report a full path: the fallback dir is its sibling
	std::string gameDir = gd;
	std::string root;
	size_t slash = gameDir.find_last_of("/\\");
	if (slash != std::string::npos)
		root = gameDir.substr(0, slash + 1);

	// same search order as the engine: the mod (and its _addon, _hd and
	// _downloads folders), then the game it falls back to
	static const char *s_suffixes[] = { "_addon", "_hd", "", "_downloads" };

	std::string fallbackDir = root + fallback;
	const std::string *dirs[] = { &gameDir, &fallbackDir };
	int dirCount = Q_stricmp(gameDir.c_str(), fallbackDir.c_str()) ? 2 : 1;

	for (int i = 0; i < dirCount; i++)
	{
		for (const char *suffix : s_suffixes)
			ScanModelDir(*dirs[i] + suffix);
	}

	CONSOLE_ECHO("[TSUGIBOT] Found %d player models for bots without a profile model.\n", (int)s_models.size());
}

// ---------------------------------------------------------------------------
// Public interface
// ---------------------------------------------------------------------------

void PlayerAppearance_Reset()
{
	s_scanned = false;
	s_models.clear();
}

bool PlayerAppearance_ModelsAllowed()
{
	if (!s_scanned)
		Scan();

	return s_modelsAllowed;
}

const char *PlayerAppearance_RandomModel()
{
	if (!s_scanned)
		Scan();

	if (s_models.empty())
		return "";

	return s_models[RANDOM_LONG(0, (int)s_models.size() - 1)].c_str();
}

void PlayerAppearance_Apply(int index, char *infobuffer, const BotProfile *profile)
{
	if (!PlayerAppearance_ModelsAllowed())
		return;

	const char *model = profile->GetModel();
	if (!model[0])
		model = PlayerAppearance_RandomModel();

	if (model[0])
		SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"model", (char *)model);

	int topColor = profile->GetTopColor();
	if (topColor < 0)
		topColor = RANDOM_LONG(0, 255);

	int bottomColor = profile->GetBottomColor();
	if (bottomColor < 0)
		bottomColor = RANDOM_LONG(0, 255);

	char value[8];
	Q_snprintf(value, sizeof(value), "%d", topColor);
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"topcolor", value);

	Q_snprintf(value, sizeof(value), "%d", bottomColor);
	SET_CLIENT_KEYVALUE(index, infobuffer, (char *)"bottomcolor", value);
}
