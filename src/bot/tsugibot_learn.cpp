// tsugibot_learn.cpp - nav mesh generation.
//
// Ported from ReGameDLL_CS dlls/bot/cs_bot_learn.cpp. In CS the first bot
// "walks" the map from its own position; here the generator runs on its own
// and is seeded from every player spawn point of the map (whatever the mod
// calls them: any "info_player_*" entity) plus both ends of every ladder, so
// separated parts of a map get covered too.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"

const float updateTimesliceDuration = 0.25f;

// Distance between a standing player's origin and its feet
const float feetOffset = HalfHumanHeight;

static std::vector<Vector> s_spawnSeeds;
static unsigned int s_nextSeed = 0;

inline CNavNode *LadderEndSearch(edict_t *pEntity, const Vector *pos, NavDirType mountDir)
{
	Vector center = *pos;
	AddDirectionVector(&center, mountDir, HalfHumanWidth);

	// Test the ladder dismount point first, then each cardinal direction one and two steps away
	for (int dir = (-1); dir < 2 * NUM_DIRECTIONS; dir++)
	{
		Vector tryPos = center;

		if (dir >= NUM_DIRECTIONS)
			AddDirectionVector(&tryPos, (NavDirType)(dir - NUM_DIRECTIONS), GenerationStepSize * 2.0f);
		else if (dir >= 0)
			AddDirectionVector(&tryPos, (NavDirType)dir, GenerationStepSize);

		// step up a rung, to ensure adjacent floors are below us
		tryPos.z += GenerationStepSize;
		SnapToGrid(&tryPos);

		// adjust height to account for sloping areas
		Vector tryNormal;
		if (GetGroundHeight(&tryPos, &tryPos.z, &tryNormal) == false)
			continue;

		// make sure this point is not on the other side of a wall
		const float fudge = 2.0f;
		TraceResult result;
		UTIL_TraceLine(center + Vector(0, 0, fudge), tryPos + Vector(0, 0, fudge), ignore_monsters, dont_ignore_glass, pEntity, &result);

		if (result.flFraction != 1.0f || result.fStartSolid)
			continue;

		// if no node exists here, create one and continue the search
		if (!CNavNode::GetNode(&tryPos))
		{
			return new CNavNode(&tryPos, &tryNormal, nullptr);
		}
	}

	return nullptr;
}

CNavGenerator::CNavGenerator()
{
	m_processMode = PROCESS_NORMAL;
	m_currentNode = nullptr;
	m_generationDir = NORTH;
	m_generationIndex = 0;
	m_spawnSeed = nullptr;
	m_spawnClassIndex = 0;
	m_lastProgressTimestamp = 0.0f;
	m_startTimestamp = 0.0f;
}

CNavNode *CNavGenerator::AddNode(const Vector *destPos, const Vector *normal, NavDirType dir, CNavNode *source)
{
	// check if a node exists at this location
	CNavNode *node = const_cast<CNavNode *>(CNavNode::GetNode(destPos));

	// if no node exists, create one
	bool useNew = false;
	if (!node)
	{
		node = new CNavNode(destPos, normal, source);
		useNew = true;
	}

	// connect source node to new node
	source->ConnectTo(node, dir);

	// optimization: if deltaZ changes very little, assume connection is commutative
	const float zTolerance = 10.0f; // 50.0f;
	if (Q_fabs(source->GetPosition()->z - destPos->z) < zTolerance)
	{
		node->ConnectTo(source, OppositeDirection(dir));
		node->MarkAsVisited(OppositeDirection(dir));
	}

	if (useNew)
	{
		// new node becomes current node
		m_currentNode = node;
	}

	Vector ceiling;
	Vector floor;
	TraceResult result;
	bool crouch = false;
	const float epsilon = 0.1f;

	for (float y = -16.0f; y <= 16.0f + epsilon; y += 16.0f)
	{
		for (float x = -16.0f; x <= 16.0f + epsilon; x += 16.0f)
		{
			floor = *destPos + Vector(x, y, 5.0f);
			ceiling = *destPos + Vector(x, y, 72.0f - epsilon);

			UTIL_TraceLine(floor, ceiling, ignore_monsters, dont_ignore_glass, nullptr, &result);

			if (result.flFraction != 1.0f)
			{
				crouch = true;
				break;
			}
		}

		if (crouch)
		{
			node->SetAttributes(NAV_CROUCH);
			break;
		}
	}

	return node;
}

void CNavGenerator::DrawProgress(float progress, const char *title)
{
	if (gpGlobals->time - m_lastProgressTimestamp < 0.5f && progress < 1.0f)
		return;

	m_lastProgressTimestamp = gpGlobals->time;
	UTIL_ShowProgressText(SharedVarArgs("%s: %d%%", title, int(progress * 100.0f)));
}

void CNavGenerator::Start()
{
	Abort();

	// throw away any nav data we have for this map
	DestroyNavigationMap();

	CONSOLE_ECHO("[TSUGIBOT] Generating the navigation mesh for '%s'...\n", STRING(gpGlobals->mapname));
	m_startTimestamp = g_engfuncs.pfnTime();
	m_lastProgressTimestamp = 0.0f;
	DrawProgress(0, "Learning map");

	BuildLadders();

	// collect every player spawn point of the map as a seed
	s_spawnSeeds.clear();
	s_nextSeed = 0;

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEdict = INDEXENT(i);
		if (!IsValidEdict(pEdict) || !pEdict->v.classname)
			continue;

		const char *classname = STRING(pEdict->v.classname);
		if (Q_strnicmp(classname, "info_player_", 12) != 0)
			continue;

		s_spawnSeeds.push_back(pEdict->v.origin);
	}

	// fall back on the players themselves (maps with no spawn entities)
	if (s_spawnSeeds.empty())
	{
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
			if (pPlayer && IsPlayerAlive(pPlayer))
				s_spawnSeeds.push_back(pPlayer->v.origin);
		}
	}

	CONSOLE_ECHO("[TSUGIBOT] %d spawn points and %d ladders to start from.\n", (int)s_spawnSeeds.size(), (int)TheNavLadderList.size());

	m_currentNode = nullptr;
	m_processMode = PROCESS_LEARN;

	if (!SeedNextSpawnPoint())
	{
		CONSOLE_ECHO("ERROR: No valid start position to generate the navigation mesh from.\n");
		m_processMode = PROCESS_NORMAL;
	}
}

void CNavGenerator::Abort()
{
	m_processMode = PROCESS_NORMAL;
	m_currentNode = nullptr;
}

// Start a new search from the next spawn point that the mesh doesn't reach yet
bool CNavGenerator::SeedNextSpawnPoint()
{
	while (s_nextSeed < s_spawnSeeds.size())
	{
		Vector pos = s_spawnSeeds[s_nextSeed++];
		SnapToGrid(&pos.x);
		SnapToGrid(&pos.y);

		Vector normal;
		if (!GetGroundHeight(&pos, &pos.z, &normal))
			continue;

		// already reached from an earlier seed
		if (CNavNode::GetNode(&pos))
			continue;

		m_currentNode = new CNavNode(&pos, &normal);
		return true;
	}

	return false;
}

// Search the world and build a map of possible movements.
// The algorithm begins at the bot's current location, and does a recursive search
// outwards, tracking all valid steps and generating a directed graph of CNavNodes.
// Sample the map one "step" in a cardinal direction to learn the map.
// Returns true if sampling needs to continue, or false if done.
bool CNavGenerator::LearnStep()
{
	// take a step
	while (true)
	{
		if (!m_currentNode)
		{
			// search is exhausted - continue search from ends of ladders
			for (CNavLadder *ladder : TheNavLadderList)
			{
				// check ladder bottom
				if ((m_currentNode = LadderEndSearch(ladder->m_entity, &ladder->m_bottom, ladder->m_dir)) != nullptr)
					break;

				// check ladder top
				if ((m_currentNode = LadderEndSearch(ladder->m_entity, &ladder->m_top, ladder->m_dir)) != nullptr)
					break;
			}

			// then from spawn points we haven't reached yet
			if (!m_currentNode)
				SeedNextSpawnPoint();

			if (!m_currentNode)
			{
				// all seeds exhausted, sampling complete
				GenerateNavigationAreaMesh();
				return false;
			}
		}

		// Take a step from this node
		for (int dir = NORTH; dir < NUM_DIRECTIONS; dir++)
		{
			if (!m_currentNode->HasVisited((NavDirType)dir))
			{
				// start at current node position
				Vector pos = *m_currentNode->GetPosition();

				// snap to grid
				int cx = SnapToGrid(pos.x);
				int cy = SnapToGrid(pos.y);

				// attempt to move to adjacent node
				switch (dir)
				{
				case NORTH: cy -= GenerationStepSize; break;
				case SOUTH: cy += GenerationStepSize; break;
				case EAST:  cx += GenerationStepSize; break;
				case WEST:  cx -= GenerationStepSize; break;
				}

				pos.x = cx;
				pos.y = cy;

				m_generationDir = (NavDirType)dir;

				// mark direction as visited
				m_currentNode->MarkAsVisited(m_generationDir);

				// test if we can move to new position
				TraceResult result;
				Vector from, to;

				// modify position to account for change in ground level during step
				to.x = pos.x;
				to.y = pos.y;

				Vector toNormal;
				if (GetGroundHeight(&pos, &to.z, &toNormal) == false)
				{
					return true;
				}

				from = *m_currentNode->GetPosition();

				Vector fromOrigin = from + Vector(0, 0, feetOffset);
				Vector toOrigin = to + Vector(0, 0, feetOffset);

				UTIL_TraceLine(fromOrigin, toOrigin, ignore_monsters, dont_ignore_glass, nullptr, &result);

				bool walkable;

				if (result.flFraction == 1.0f && !result.fStartSolid)
				{
					// the trace didnt hit anything - clear
					float toGround = to.z;
					float fromGround = from.z;

					float epsilon = 0.1f;

					// check if ledge is too high to reach or will cause us to fall to our death
					if (toGround - fromGround > JumpCrouchHeight + epsilon || fromGround - toGround > DeathDrop)
					{
						walkable = false;
					}
					else
					{
						// check surface normals along this step to see if we would cross any impassable slopes
						Vector delta = to - from;
						const float inc = 2.0f;
						float along = inc;
						bool done = false;
						float ground;
						Vector normal;

						walkable = true;

						while (!done)
						{
							Vector p;

							// need to guarantee that we test the exact edges
							if (along >= GenerationStepSize)
							{
								p = to;
								done = true;
							}
							else
							{
								p = from + delta * (along / GenerationStepSize);
							}

							if (GetGroundHeight(&p, &ground, &normal) == false)
							{
								walkable = false;
								break;
							}

							// check for maximum allowed slope
							if (normal.z < 0.7f)
							{
								walkable = false;
								break;
							}

							along += inc;
						}
					}
				}
				// TraceLine hit something...
				else
				{
					if (result.pHit && IsEntityWalkable(VARS(result.pHit), WALK_THRU_EVERYTHING))
					{
						walkable = true;
					}
					else
					{
						walkable = false;
					}
				}

				// if we're incrementally generating, don't overlap existing nav areas
				CNavArea *overlap = TheNavAreaGrid.GetNavArea(&to, HumanHeight);
				if (overlap)
				{
					walkable = false;
				}

				if (walkable)
				{
					// we can move here
					// create a new navigation node, and update current node pointer
					AddNode(&to, &toNormal, m_generationDir, m_currentNode);
				}

				return true;
			}
		}

		// all directions have been searched from this node - pop back to its parent and continue
		m_currentNode = m_currentNode->GetParent();
	}
}

void CNavGenerator::UpdateLearnProcess()
{
	float startTime = g_engfuncs.pfnTime();
	while (g_engfuncs.pfnTime() - startTime < updateTimesliceDuration)
	{
		if (LearnStep() == false)
		{
			StartAnalyzeAlphaProcess();
			return;
		}
	}

	// the node count is the only progress measure we have while sampling
	UTIL_ShowProgressText(SharedVarArgs("Learning map: %u nodes", CNavNode::GetListLength()));
}

void CNavGenerator::StartAnalysis()
{
	Abort();

	CONSOLE_ECHO("[TSUGIBOT] Analyzing the navigation mesh for '%s'...\n", STRING(gpGlobals->mapname));
	m_startTimestamp = g_engfuncs.pfnTime();
	m_lastProgressTimestamp = 0.0f;

	StartAnalyzeAlphaProcess();
}

void CNavGenerator::StartAnalyzeAlphaProcess()
{
	m_processMode = PROCESS_ANALYZE_ALPHA;
	m_generationIndex = 0;
	m_generationIter = TheNavAreaList.begin();

	CONSOLE_ECHO("[TSUGIBOT] %d navigation areas, analyzing hiding spots...\n", (int)TheNavAreaList.size());

	ApproachAreaAnalysisPrep();
	DestroyHidingSpots();

	DrawProgress(0, "Analyzing hiding spots");
}

bool CNavGenerator::AnalyzeAlphaStep()
{
	if (m_generationIter == TheNavAreaList.end())
		return false;

	CNavArea *area = (*m_generationIter);
	++m_generationIter;
	m_generationIndex++;

	area->ComputeHidingSpots();
	area->ComputeApproachAreas();
	return true;
}

void CNavGenerator::UpdateAnalyzeAlphaProcess()
{
	float startTime = g_engfuncs.pfnTime();
	while (g_engfuncs.pfnTime() - startTime < updateTimesliceDuration)
	{
		if (AnalyzeAlphaStep() == false)
		{
			DrawProgress(0.5f, "Analyzing hiding spots");
			CleanupApproachAreaAnalysisPrep();
			StartAnalyzeBetaProcess();
			return;
		}
	}

	float progress = (double(m_generationIndex) / double(Q_max<size_t>(TheNavAreaList.size(), 1))) * 0.5f;
	DrawProgress(progress, "Analyzing hiding spots");
}

void CNavGenerator::StartAnalyzeBetaProcess()
{
	m_processMode = PROCESS_ANALYZE_BETA;
	m_generationIndex = 0;
	m_generationIter = TheNavAreaList.begin();

	CONSOLE_ECHO("[TSUGIBOT] Analyzing approach points...\n");
}

bool CNavGenerator::AnalyzeBetaStep()
{
	if (m_generationIter == TheNavAreaList.end())
		return false;

	CNavArea *area = (*m_generationIter);
	++m_generationIter;
	m_generationIndex++;

	area->ComputeSpotEncounters();
	area->ComputeSniperSpots();
	return true;
}

void CNavGenerator::UpdateAnalyzeBetaProcess()
{
	float startTime = g_engfuncs.pfnTime();
	while (g_engfuncs.pfnTime() - startTime < updateTimesliceDuration)
	{
		if (AnalyzeBetaStep() == false)
		{
			DrawProgress(1, "Analyzing approach points");
			StartSaveProcess();
			return;
		}
	}

	float progress = (double(m_generationIndex) / double(Q_max<size_t>(TheNavAreaList.size(), 1)) + 1.0f) * 0.5f;
	DrawProgress(progress, "Analyzing approach points");
}

void CNavGenerator::StartSaveProcess()
{
	m_processMode = PROCESS_SAVE;
}

void CNavGenerator::UpdateSaveProcess()
{
	char filename[256];
	Q_strlcpy(filename, TheTsugiBots()->GetNavMapFilename());

	char msg[512];
	if (SaveNavigationMap(filename))
		Q_snprintf(msg, sizeof(msg), "Navigation file '%s' saved (%d areas, %.0f seconds).", filename, (int)TheNavAreaList.size(), g_engfuncs.pfnTime() - m_startTimestamp);
	else
		Q_snprintf(msg, sizeof(msg), "ERROR: Cannot save navigation file '%s'.", filename);

	HintMessageToAllPlayers(msg);
	CONSOLE_ECHO("[TSUGIBOT] %s\n", msg);

	m_processMode = PROCESS_NORMAL;

	// tell bot manager that the analysis is completed
	if (TheTsugiBots())
		TheTsugiBots()->AnalysisCompleted();
}

void CNavGenerator::Update()
{
	switch (m_processMode)
	{
	case PROCESS_LEARN:         UpdateLearnProcess(); break;
	case PROCESS_ANALYZE_ALPHA: UpdateAnalyzeAlphaProcess(); break;
	case PROCESS_ANALYZE_BETA:  UpdateAnalyzeBetaProcess(); break;
	case PROCESS_SAVE:          UpdateSaveProcess(); break;
	default: break;
	}
}
