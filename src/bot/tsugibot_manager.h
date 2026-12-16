// tsugibot_manager.h - owns the bots and the nav mesh for the current map.
//
// Merges ReGameDLL_CS's CBotManager and CCSBotManager, minus CS scenarios
// (zones, bomb, hostages, radio). In a Metamod plugin the manager is also
// where engine hooks are turned into bot events: player deaths, damage,
// footsteps, gunfire, explosions, doors and breakables.

#pragma once

class CTsugiBot;

// Incremental nav mesh generation ("map learning"), from cs_bot_learn.cpp.
// In CS a bot drives it; here it runs on its own, seeded from every player
// spawn point and every ladder.
class CNavGenerator
{
public:
	CNavGenerator();

	void Start();					// begin generating the current map
	void StartAnalysis();			// re-run hiding spot / approach analysis on the current mesh, then save
	void Update();					// run one time slice; call every frame
	void Abort();

	bool IsActive() const { return m_processMode != PROCESS_NORMAL; }

private:
	enum ProcessType
	{
		PROCESS_NORMAL,
		PROCESS_LEARN,
		PROCESS_ANALYZE_ALPHA,
		PROCESS_ANALYZE_BETA,
		PROCESS_SAVE,
	}
	m_processMode;

	CNavNode *AddNode(const Vector *destPos, const Vector *normal, NavDirType dir, CNavNode *source);
	bool SeedNextSpawnPoint();

	void UpdateLearnProcess();
	bool LearnStep();

	void StartAnalyzeAlphaProcess();
	void UpdateAnalyzeAlphaProcess();
	bool AnalyzeAlphaStep();

	void StartAnalyzeBetaProcess();
	void UpdateAnalyzeBetaProcess();
	bool AnalyzeBetaStep();

	void StartSaveProcess();
	void UpdateSaveProcess();

	void DrawProgress(float progress, const char *title);

	CNavNode *m_currentNode;
	NavDirType m_generationDir;
	unsigned int m_generationIndex;
	NavAreaList::iterator m_generationIter;

	edict_t *m_spawnSeed;			// last spawn entity used as a seed
	int m_spawnClassIndex;
	float m_lastProgressTimestamp;
	float m_startTimestamp;
};

class CTsugiBotManager
{
public:
	CTsugiBotManager();
	~CTsugiBotManager();

	// engine / game DLL notifications (see plugin.cpp)
	void ServerActivate();
	void ServerDeactivate();
	void StartFrame();
	void ClientPutInServer(edict_t *pPlayer);
	void ClientDisconnect(edict_t *pPlayer);
	void OnEmitSound(edict_t *pEntity, const char *sample, float volume);
	void OnPlaybackEvent(edict_t *pInvoker);
	void OnDeathMsg(int killerIndex, int victimIndex);
	void OnFreeEntPrivateData(edict_t *pEntity);
	void OnTouch(edict_t *pTouched, edict_t *pOther);

	// Events are propagated to all bots.
	void OnEvent(GameEventType event, edict_t *pEntity = nullptr, edict_t *pOther = nullptr);

	unsigned int GetPlayerPriority(edict_t *pPlayer) const;	// return priority of player (0 = max pri)

	CTsugiBot *GetBot(const edict_t *pPlayer) const;			// the bot driving this player, or NULL
	CTsugiBot *GetBotByIndex(int playerIndex) const;
	void KickBot(CTsugiBot *pBot);

	bool LoadNavigationMap();
	const char *GetNavMapFilename() const;					// return the filename for this map's "nav" file

	void OnDestroyNavDataNotify(NavNotifyDestroyType navNotifyType, void *dead);

	bool IsLearningMap() const { return m_generator.IsActive(); }
	void GenerateNavigationMap();							// start building the nav mesh for this map
	bool IsAnalysisRequested() const { return m_isAnalysisRequested; }
	void RequestAnalysis() { m_isAnalysisRequested = true; }
	void AckAnalysisRequest() { m_isAnalysisRequested = false; }
	void AnalysisCompleted();

	// difficulty levels
	static BotDifficultyType GetDifficultyLevel()
	{
		if (cv_bot_difficulty.value < 0.9f)
			return BOT_EASY;

		if (cv_bot_difficulty.value < 1.9f)
			return BOT_NORMAL;

		if (cv_bot_difficulty.value < 2.9f)
			return BOT_HARD;

		return BOT_EXPERT;
	}

	float GetLastSeenEnemyTimestamp() const { return m_lastSeenEnemyTimestamp; }	// return the last time anyone has seen an enemy
	void SetLastSeenEnemyTimestamp() { m_lastSeenEnemyTimestamp = gpGlobals->time; }

	bool AllowRogues() const { return cv_bot_allow_rogues.value != 0.0f; }

	Place GetNavPlace() const { return m_navPlace; }
	void SetNavPlace(Place place) { m_navPlace = place; }

	void MonitorBotCVars();
	void MaintainBotQuota();

	CTsugiBot *AddBot(const BotProfile *profile);
	#define FROM_CONSOLE true
	bool BotAddCommand(bool isFromConsole = false, const char *profileName = nullptr);	// process the "tsugibot_add" console command

	void ServerCommand(const char *pcmd);					// "tsugibot_*" server console commands
	void RegisterServerCommands();

	bool IsServerActive() const { return m_bServerActive; }

private:
	void UpdatePlayerTracking();							// turn player state changes into events

	CTsugiBot *m_bots[33];										// indexed by player index

	bool m_isMapDataLoaded;									// true if we've attempted to load map data
	bool m_isAnalysisRequested;
	bool m_bServerActive;
	bool m_autoGenerateChecked;

	CNavGenerator m_generator;

	NavEditCmdType m_editCmd;
	Place m_navPlace;

	float m_flNextCVarCheck;
	float m_lastSeenEnemyTimestamp;
	float m_serverActiveTimestamp;
	float m_restartMapTimestamp;								// when to restart the map after building the nav mesh, 0 = never
	float m_lastFrameTime;										// gpGlobals->time of the previous StartFrame

	// per player bookkeeping to synthesize events
	struct PlayerTrack
	{
		bool wasAlive;
		float lastHealth;
		float nextFootstepTimestamp;
		bool wasOnGround;
		float fallVelocity;
		edict_t *lastKiller;
		float lastKillerTimestamp;
	};
	PlayerTrack m_track[33];
};

extern CTsugiBotManager *g_pTsugiBotManager;

inline CTsugiBotManager *TheTsugiBots()
{
	return g_pTsugiBotManager;
}

const char *GetNavEditPlaceName();
