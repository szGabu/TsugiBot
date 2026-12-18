#include "tsugibot_common.h"
#include "nav/nav_all.h"

// Determine actual path positions
bool CNavPath::ComputePathPositions()
{
	if (m_segmentCount == 0)
		return false;

	// start in first area's center
	m_path[0].pos = *m_path[0].area->GetCenter();
	m_path[0].ladder = nullptr;
	m_path[0].how = NUM_TRAVERSE_TYPES;

	for (int i = 1; i < m_segmentCount; i++)
	{
		const PathSegment *from = &m_path[i - 1];
		PathSegment *to = &m_path[i];

		// walk along the floor to the next area
		if (to->how <= GO_WEST)
		{
			to->ladder = nullptr;

			// compute next point, keeping path as straight as possible
			from->area->ComputeClosestPointInPortal(to->area, (NavDirType)to->how, &from->pos, &to->pos);

			// move goal position into the goal area a bit
			// how far to "step into" an area - must be less than min area size
			const float stepInDist = 5.0f;
			AddDirectionVector(&to->pos, (NavDirType)to->how, stepInDist);

			// we need to walk out of "from" area, so keep Z where we can reach it
			to->pos.z = from->area->GetZ(&to->pos);

			// if this is a "jump down" connection, we must insert an additional point on the path
			if (to->area->IsConnected(from->area, NUM_DIRECTIONS) == false)
			{
				// this is a "jump down" link
				// compute direction of path just prior to "jump down"
				Vector2D dir;
				DirectionToVector2D((NavDirType)to->how, &dir);

				// shift top of "jump down" out a bit to "get over the ledge"
				const float pushDist = 25.0f;
				to->pos.x += pushDist * dir.x;
				to->pos.y += pushDist * dir.y;

				// insert a duplicate node to represent the bottom of the fall
				if (m_segmentCount < MAX_PATH_SEGMENTS - 1)
				{
					// copy nodes down
					for (int j = m_segmentCount; j > i; j--)
						m_path[j] = m_path[j - 1];

					// path is one node longer
					m_segmentCount++;

					// move index ahead into the new node we just duplicated
					i++;

					m_path[i].pos.x = to->pos.x + pushDist * dir.x;
					m_path[i].pos.y = to->pos.y + pushDist * dir.y;

					// put this one at the bottom of the fall
					m_path[i].pos.z = to->area->GetZ(&m_path[i].pos);
				}
			}
		}
		// to get to next area, must go up a ladder
		else if (to->how == GO_LADDER_UP)
		{
			// find our ladder
			const NavLadderList *list = from->area->GetLadderList(LADDER_UP);
			NavLadderList::const_iterator iter;
			for (iter = list->begin(); iter != list->end(); iter++)
			{
				CNavLadder *ladder = (*iter);

				// can't use "behind" area when ascending...
				if (ladder->m_topForwardArea == to->area || ladder->m_topLeftArea == to->area || ladder->m_topRightArea == to->area)
				{
					to->ladder = ladder;
					to->pos = ladder->m_bottom;
					AddDirectionVector(&to->pos, ladder->m_dir, 2.0f * HalfHumanWidth);
					break;
				}
			}

			if (iter == list->end())
			{
				//PrintIfWatched( "ERROR: Can't find ladder in path\n" );
				return false;
			}
		}
		// to get to next area, must go down a ladder
		else if (to->how == GO_LADDER_DOWN)
		{
			// find our ladder
			const NavLadderList *list = from->area->GetLadderList(LADDER_DOWN);
			NavLadderList::const_iterator iter;
			for (iter = list->begin(); iter != list->end(); iter++)
			{
				CNavLadder *ladder = (*iter);

				if (ladder->m_bottomArea == to->area)
				{
					to->ladder = ladder;
					to->pos = ladder->m_top;
					AddDirectionVector(&to->pos, OppositeDirection(ladder->m_dir), 2.0f * HalfHumanWidth);
					break;
				}
			}
			if (iter == list->end())
			{
				//PrintIfWatched( "ERROR: Can't find ladder in path\n" );
				return false;
			}
		}
		// ride a lift: aim for the middle of the area it takes us to
		else
		{
			to->ladder = nullptr;
			to->pos = *to->area->GetCenter();
		}
	}

	return true;
}

// Return true if position is at the end of the path
bool CNavPath::IsAtEnd(const Vector &pos) const
{
	if (!IsValid())
		return false;

	const float epsilon = 20.0f;
	return (pos - GetEndpoint()).IsLengthLessThan(epsilon);
}

// Return length of path from start to finish
float CNavPath::GetLength() const
{
	float length = 0.0f;
	for (int i = 1; i < GetSegmentCount(); i++)
	{
		length += (m_path[i].pos - m_path[i - 1].pos).Length();
	}

	return length;
}

// Return point a given distance along the path - if distance is out of path bounds, point is clamped to start/end
// TODO: Be careful of returning "positions" along one-way drops, ladders, etc.
NOXREF bool CNavPath::GetPointAlongPath(float distAlong, Vector *pointOnPath) const
{
	if (!IsValid() || !pointOnPath)
		return false;

	if (distAlong <= 0.0f)
	{
		*pointOnPath = m_path[0].pos;
		return true;
	}

	float lengthSoFar = 0.0f;
	float segmentLength;
	Vector dir;
	for (int i = 1; i < GetSegmentCount(); i++)
	{
		dir = m_path[i].pos - m_path[i - 1].pos;
		segmentLength = dir.Length();

		if (segmentLength + lengthSoFar >= distAlong)
		{
			// desired point is on this segment of the path
			float delta = distAlong - lengthSoFar;
			float t = delta / segmentLength;

			*pointOnPath = m_path[i].pos + t * dir;

			return true;
		}

		lengthSoFar += segmentLength;
	}

	*pointOnPath = m_path[GetSegmentCount() - 1].pos;
	return true;
}

// Return the node index closest to the given distance along the path without going over - returns (-1) if error
int CNavPath::GetSegmentIndexAlongPath(float distAlong) const
{
	if (!IsValid())
		return -1;

	if (distAlong <= 0.0f)
	{
		return 0;
	}

	float lengthSoFar = 0.0f;
	Vector dir;
	for (int i = 1; i < GetSegmentCount(); i++)
	{
		lengthSoFar += (m_path[i].pos - m_path[i - 1].pos).Length();

		if (lengthSoFar > distAlong)
		{
			return i - 1;
		}
	}

	return GetSegmentCount() - 1;
}

// Compute closest point on path to given point
// NOTE: This does not do line-of-sight tests, so closest point may be thru the floor, etc
NOXREF bool CNavPath::FindClosestPointOnPath(const Vector *worldPos, int startIndex, int endIndex, Vector *close) const
{
	if (!IsValid() || !close)
		return false;

	Vector along, toWorldPos;
	Vector pos;
	const Vector *from, *to;
	float length;
	float closeLength;
	float closeDistSq = 9999999999.9;
	float distSq;

	for (int i = startIndex; i <= endIndex; i++)
	{
		from = &m_path[i - 1].pos;
		to = &m_path[i].pos;

		// compute ray along this path segment
		along = *to - *from;

		// make it a unit vector along the path
		length = along.NormalizeInPlace();

		// compute vector from start of segment to our point
		toWorldPos = *worldPos - *from;

		// find distance of closest point on ray
		closeLength = DotProduct(toWorldPos, along);

		// constrain point to be on path segment
		if (closeLength <= 0.0f)
			pos = *from;
		else if (closeLength >= length)
			pos = *to;
		else
			pos = *from + closeLength * along;

		distSq = (pos - *worldPos).LengthSquared();

		// keep the closest point so far
		if (distSq < closeDistSq)
		{
			closeDistSq = distSq;
			*close = pos;
		}
	}

	return true;
}

// Build trivial path when start and goal are in the same nav area
bool CNavPath::BuildTrivialPath(const Vector *start, const Vector *goal)
{
	m_segmentCount = 0;

	CNavArea *startArea = TheNavAreaGrid.GetNearestNavArea(start);
	if (!startArea)
		return false;

	CNavArea *goalArea = TheNavAreaGrid.GetNearestNavArea(goal);
	if (!goalArea)
		return false;

	m_segmentCount = 2;

	m_path[0].area = startArea;
	m_path[0].pos.x = start->x;
	m_path[0].pos.y = start->y;
	m_path[0].pos.z = startArea->GetZ(start);
	m_path[0].ladder = nullptr;
	m_path[0].how = NUM_TRAVERSE_TYPES;

	m_path[1].area = goalArea;
	m_path[1].pos.x = goal->x;
	m_path[1].pos.y = goal->y;
	m_path[1].pos.z = goalArea->GetZ(goal);
	m_path[1].ladder = nullptr;
	m_path[1].how = NUM_TRAVERSE_TYPES;

	return true;
}

// Draw the path for debugging
void CNavPath::Draw()
{
	if (!IsValid())
		return;

	for (int i = 1; i < m_segmentCount; i++)
	{
		UTIL_DrawBeamPoints(m_path[i - 1].pos + Vector(0, 0, HalfHumanHeight), m_path[i].pos + Vector(0, 0, HalfHumanHeight), 2, 255, 75, 0);
	}
}

// Check line of sight from 'anchor' node on path to subsequent nodes until
// we find a node that can't been seen from 'anchor'
int CNavPath::FindNextOccludedNode(int anchor)
{
	for (int i = anchor + 1; i < m_segmentCount; i++)
	{
		// don't remove ladder nodes
		if (m_path[i].ladder)
			return i;

		if (!IsWalkableTraceLineClear(m_path[anchor].pos, m_path[i].pos))
		{
			// cant see this node from anchor node
			return i;
		}

		Vector anchorPlusHalf =  m_path[anchor].pos + Vector(0, 0, HalfHumanHeight);
		Vector iPlusHalf =  m_path[i].pos + Vector(0, 0, HalfHumanHeight);
		if (!IsWalkableTraceLineClear(anchorPlusHalf, iPlusHalf))
		{
			// cant see this node from anchor node
			return i;
		}

		Vector anchorPlusFull =  m_path[anchor].pos + Vector(0, 0, HumanHeight);
		Vector iPlusFull = m_path[i].pos + Vector(0, 0, HumanHeight);
		if (!IsWalkableTraceLineClear(anchorPlusFull, iPlusFull))
		{
			// cant see this node from anchor node
			return i;
		}
	}

	return m_segmentCount;
}

// Smooth out path, removing redundant nodes
void CNavPath::Optimize()
{
	// DONT USE THIS: Optimizing the path results in cutting thru obstacles
#if 0
	if (m_segmentCount < 3)
		return;

	int anchor = 0;
	while (anchor < m_segmentCount)
	{
		int occluded = FindNextOccludedNode(anchor);
		int nextAnchor = occluded - 1;

		if (nextAnchor > anchor)
		{
			// remove redundant nodes between anchor and nextAnchor
			int removeCount = nextAnchor - anchor - 1;
			if (removeCount > 0)
			{
				for (int i = nextAnchor; i < m_segmentCount; i++)
				{
					m_path[i - removeCount] = m_path[i];
				}
				m_segmentCount -= removeCount;
			}
		}

		anchor++;
	}
#endif
}
