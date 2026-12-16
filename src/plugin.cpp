// plugin.cpp - Metamod-P entry points and hooks for TsugiBot.
//
// The bot AI never touches the game DLL's classes: everything it needs is
// read from edicts, user messages, sounds and events, so the plugin can run
// next to any Half-Life game DLL.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"

// ---------------------------------------------------------------------------
// Engine and Metamod globals
// ---------------------------------------------------------------------------
enginefuncs_t g_engfuncs;
globalvars_t *gpGlobals;

meta_globals_t  *gpMetaGlobals;
gamedll_funcs_t *gpGamedllFuncs;
mutil_funcs_t   *gpMetaUtilFuncs;

plugin_info_t Plugin_info = {
	META_INTERFACE_VERSION,	// ifvers
	"TsugiBot",				// name
	TSUGIBOT_VERSION,			// version
	__DATE__,				// date
	"TsugiBot",				// author
	"",						// url
	"TSUGIBOT",				// logtag
	PT_STARTUP,				// loadable: needs to precache and see the map start
	PT_ANYPAUSE,			// unloadable
};

static void PrecacheResources()
{
	g_iBeamSprite = PRECACHE_MODEL("sprites/laserbeam.spr");

	// nav editor feedback
	static const char *const s_sounds[] =
	{
		"buttons/blip1.wav",
		"buttons/blip2.wav",
		"buttons/bell1.wav",
		"buttons/button10.wav",
		"buttons/button11.wav",
		"buttons/lightswitch2.wav",
		"buttons/latchunlocked2.wav",
	};

	for (const char *sound : s_sounds)
		PRECACHE_SOUND((char *)sound);
}

// ---------------------------------------------------------------------------
// Game DLL hooks
// ---------------------------------------------------------------------------
static int DLL_Spawn(edict_t *pent)
{
	// the world spawns first: perfect time to precache
	if (pent && FStrEq(STRING(pent->v.classname), "worldspawn"))
		PrecacheResources();

	RETURN_META_VALUE(MRES_IGNORED, 0);
}

static void DLL_Touch(edict_t *pentTouched, edict_t *pentOther)
{
	if (g_pTsugiBotManager && pentTouched && (pentTouched->v.flags & FL_FAKECLIENT))
		g_pTsugiBotManager->OnTouch(pentTouched, pentOther);

	RETURN_META(MRES_IGNORED);
}

static void DLL_ClientDisconnect(edict_t *pEntity)
{
	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ClientDisconnect(pEntity);

	RETURN_META(MRES_IGNORED);
}

static void DLL_ServerDeactivate()
{
	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ServerDeactivate();

	RETURN_META(MRES_IGNORED);
}

static void DLL_StartFrame()
{
	Bot_SyncCVars();

	if (g_pTsugiBotManager)
		g_pTsugiBotManager->StartFrame();

	RETURN_META(MRES_IGNORED);
}

static DLL_FUNCTIONS gDllFunctionTable;

C_DLLEXPORT int GetEntityAPI2(DLL_FUNCTIONS *pFunctionTable, int *interfaceVersion)
{
	if (!pFunctionTable || *interfaceVersion != INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gDllFunctionTable, 0, sizeof(gDllFunctionTable));
	gDllFunctionTable.pfnSpawn = DLL_Spawn;
	gDllFunctionTable.pfnTouch = DLL_Touch;
	gDllFunctionTable.pfnClientDisconnect = DLL_ClientDisconnect;
	gDllFunctionTable.pfnServerDeactivate = DLL_ServerDeactivate;
	gDllFunctionTable.pfnStartFrame = DLL_StartFrame;

	memcpy(pFunctionTable, &gDllFunctionTable, sizeof(DLL_FUNCTIONS));
	return TRUE;
}

// Post hooks: run after the game DLL has done its part
static void DLL_ServerActivate_Post(edict_t *pEdictList, int edictCount, int clientMax)
{
	BotMessages_LookupIds();

	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ServerActivate();

	RETURN_META(MRES_IGNORED);
}

static void DLL_ClientPutInServer_Post(edict_t *pEntity)
{
	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ClientPutInServer(pEntity);

	RETURN_META(MRES_IGNORED);
}

static DLL_FUNCTIONS gDllFunctionTable_Post;

C_DLLEXPORT int GetEntityAPI2_Post(DLL_FUNCTIONS *pFunctionTable, int *interfaceVersion)
{
	if (!pFunctionTable || *interfaceVersion != INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gDllFunctionTable_Post, 0, sizeof(gDllFunctionTable_Post));
	gDllFunctionTable_Post.pfnServerActivate = DLL_ServerActivate_Post;
	gDllFunctionTable_Post.pfnClientPutInServer = DLL_ClientPutInServer_Post;

	memcpy(pFunctionTable, &gDllFunctionTable_Post, sizeof(DLL_FUNCTIONS));
	return TRUE;
}

// ---------------------------------------------------------------------------
// Engine hooks
// ---------------------------------------------------------------------------

// user messages: weapon inventory, ammo and kills
static void Eng_MessageBegin(int msg_dest, int msg_type, const float *pOrigin, edict_t *ed)
{
	BotMessages_Begin(msg_dest, msg_type, pOrigin, ed);
	RETURN_META(MRES_IGNORED);
}

static void Eng_MessageEnd()
{
	BotMessages_End();
	RETURN_META(MRES_IGNORED);
}

static void Eng_WriteByte(int iValue)     { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteChar(int iValue)     { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteShort(int iValue)    { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteLong(int iValue)     { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteAngle(float flValue) { BotMessages_WriteFloat(flValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteCoord(float flValue) { BotMessages_WriteFloat(flValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteEntity(int iValue)   { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }

static void Eng_WriteString(const char *sz)
{
	BotMessages_WriteString(sz);
	RETURN_META(MRES_IGNORED);
}

// sounds: footsteps are synthesized from movement, everything else is heard here
static void Eng_EmitSound(edict_t *entity, int channel, const char *sample, float volume, float attenuation, int fFlags, int pitch)
{
	if (g_pTsugiBotManager && entity && sample)
		g_pTsugiBotManager->OnEmitSound(entity, sample, volume);

	RETURN_META(MRES_IGNORED);
}

// client side weapon events (HL25 style weapons fire through these)
static void Eng_PlaybackEvent(int flags, const edict_t *pInvoker, unsigned short eventindex, float delay,
	float *origin, float *angles, float fparam1, float fparam2, int iparam1, int iparam2, int bparam1, int bparam2)
{
	if (g_pTsugiBotManager && pInvoker)
		g_pTsugiBotManager->OnPlaybackEvent(const_cast<edict_t *>(pInvoker));

	RETURN_META(MRES_IGNORED);
}

// bots issue client commands ("weapon_shotgun") through the game DLL: answer
// the argument queries for them while such a command runs
static const char *Eng_Cmd_Args()
{
	if (IsFakeClientCommandRunning())
		RETURN_META_VALUE(MRES_SUPERCEDE, FakeCmd_Args());

	RETURN_META_VALUE(MRES_IGNORED, nullptr);
}

static const char *Eng_Cmd_Argv(int argc)
{
	if (IsFakeClientCommandRunning())
		RETURN_META_VALUE(MRES_SUPERCEDE, FakeCmd_Argv(argc));

	RETURN_META_VALUE(MRES_IGNORED, nullptr);
}

static int Eng_Cmd_Argc()
{
	if (IsFakeClientCommandRunning())
		RETURN_META_VALUE(MRES_SUPERCEDE, FakeCmd_Argc());

	RETURN_META_VALUE(MRES_IGNORED, 0);
}

static enginefuncs_t gEngineFunctionTable;

C_DLLEXPORT int GetEngineFunctions(enginefuncs_t *pengfuncsFromEngine, int *interfaceVersion)
{
	if (!pengfuncsFromEngine || *interfaceVersion != ENGINE_INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = ENGINE_INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gEngineFunctionTable, 0, sizeof(gEngineFunctionTable));
	gEngineFunctionTable.pfnMessageBegin = Eng_MessageBegin;
	gEngineFunctionTable.pfnMessageEnd = Eng_MessageEnd;
	gEngineFunctionTable.pfnWriteByte = Eng_WriteByte;
	gEngineFunctionTable.pfnWriteChar = Eng_WriteChar;
	gEngineFunctionTable.pfnWriteShort = Eng_WriteShort;
	gEngineFunctionTable.pfnWriteLong = Eng_WriteLong;
	gEngineFunctionTable.pfnWriteAngle = Eng_WriteAngle;
	gEngineFunctionTable.pfnWriteCoord = Eng_WriteCoord;
	gEngineFunctionTable.pfnWriteString = Eng_WriteString;
	gEngineFunctionTable.pfnWriteEntity = Eng_WriteEntity;
	gEngineFunctionTable.pfnEmitSound = Eng_EmitSound;
	gEngineFunctionTable.pfnPlaybackEvent = Eng_PlaybackEvent;
	gEngineFunctionTable.pfnCmd_Args = Eng_Cmd_Args;
	gEngineFunctionTable.pfnCmd_Argv = Eng_Cmd_Argv;
	gEngineFunctionTable.pfnCmd_Argc = Eng_Cmd_Argc;

	memcpy(pengfuncsFromEngine, &gEngineFunctionTable, sizeof(enginefuncs_t));
	return TRUE;
}

// learn user message ids as the game DLL registers them
static int Eng_RegUserMsg_Post(const char *pszName, int iSize)
{
	BotMessages_OnRegUserMsg(pszName, META_RESULT_ORIG_RET(int));
	RETURN_META_VALUE(MRES_IGNORED, 0);
}

static enginefuncs_t gEngineFunctionTable_Post;

C_DLLEXPORT int GetEngineFunctions_Post(enginefuncs_t *pengfuncsFromEngine, int *interfaceVersion)
{
	if (!pengfuncsFromEngine || *interfaceVersion != ENGINE_INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = ENGINE_INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gEngineFunctionTable_Post, 0, sizeof(gEngineFunctionTable_Post));
	gEngineFunctionTable_Post.pfnRegUserMsg = Eng_RegUserMsg_Post;

	memcpy(pengfuncsFromEngine, &gEngineFunctionTable_Post, sizeof(enginefuncs_t));
	return TRUE;
}

static META_FUNCTIONS gMetaFunctionTable = {
	nullptr,					// pfnGetEntityAPI
	nullptr,					// pfnGetEntityAPI_Post
	GetEntityAPI2,				// pfnGetEntityAPI2
	GetEntityAPI2_Post,			// pfnGetEntityAPI2_Post
	nullptr,					// pfnGetNewDLLFunctions
	nullptr,					// pfnGetNewDLLFunctions_Post
	GetEngineFunctions,			// pfnGetEngineFunctions
	GetEngineFunctions_Post,	// pfnGetEngineFunctions_Post
};

// ---------------------------------------------------------------------------
// Entry points
// ---------------------------------------------------------------------------
C_DLLEXPORT FORCE_STACK_ALIGN void WINAPI GiveFnptrsToDll(enginefuncs_t *pengfuncsFromEngine, globalvars_t *pGlobals)
{
	memcpy(&g_engfuncs, pengfuncsFromEngine, sizeof(enginefuncs_t));
	gpGlobals = pGlobals;
}

C_DLLEXPORT FORCE_STACK_ALIGN int Meta_Query(char * /*ifvers*/, plugin_info_t **pPlugInfo, mutil_funcs_t *pMetaUtilFuncs)
{
	*pPlugInfo = &Plugin_info;
	gpMetaUtilFuncs = pMetaUtilFuncs;
	return TRUE;
}

C_DLLEXPORT FORCE_STACK_ALIGN int Meta_Attach(PLUG_LOADTIME now, META_FUNCTIONS *pFunctionTable, meta_globals_t *pMGlobals, gamedll_funcs_t *pGamedllFuncs)
{
	if (!pMGlobals || !pFunctionTable)
		return FALSE;

	gpMetaGlobals = pMGlobals;
	gpGamedllFuncs = pGamedllFuncs;
	memcpy(pFunctionTable, &gMetaFunctionTable, sizeof(META_FUNCTIONS));

	Bot_RegisterCVars();

	if (!g_pTsugiBotManager)
		g_pTsugiBotManager = new CTsugiBotManager;

	g_pTsugiBotManager->RegisterServerCommands();

	SERVER_PRINT("[TSUGIBOT] TsugiBot " TSUGIBOT_VERSION " loaded. Type \"tsugibot_about\" for help.\n");
	return TRUE;
}

C_DLLEXPORT FORCE_STACK_ALIGN int Meta_Detach(PLUG_LOADTIME now, PL_UNLOAD_REASON reason)
{
	if (g_pTsugiBotManager)
	{
		// kick our fake clients: nothing would drive them anymore
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CTsugiBot *pBot = g_pTsugiBotManager->GetBotByIndex(i);
			if (pBot)
				g_pTsugiBotManager->KickBot(pBot);
		}

		g_pTsugiBotManager->ServerDeactivate();

		delete g_pTsugiBotManager;
		g_pTsugiBotManager = nullptr;
	}

	return TRUE;
}
