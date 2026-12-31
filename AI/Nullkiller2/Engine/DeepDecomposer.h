/*
* DeepDecomposer.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#pragma once

#include "../Goals/AbstractGoal.h"

namespace NK2AI
{

struct GoalHash
{
	uint64_t operator()(const Goals::TSubgoal & goal) const
	{
		return goal->getHash();
	}
};

using TGoalHashSet = std::unordered_map<Goals::TSubgoal, Goals::TGoalVec, GoalHash>;

class DeepDecomposer
{
private:
	std::vector<Goals::TGoalVec> goals;
	std::vector<TGoalHashSet> decompositionCache;
	int depth;
	const Nullkiller * aiNk;

public:
	DeepDecomposer(const Nullkiller * aiNk);
	void reset();
	void decompose(Goals::TGoalVec & results, Goals::TSubgoal behavior, int depthLimit);

private:
	/// Adds goal to the next depth, keeping only the cheapest route to each intermediate goal
	void addAbstractGoal(Goals::TGoalVec & nextGoals, const Goals::TSubgoal & subgoal);
	float getMovementCost(const Goals::TSubgoal & goal) const;
	Goals::TSubgoal aggregateGoals(int startDepth, Goals::TSubgoal last);
	Goals::TSubgoal unwrapComposition(Goals::TSubgoal goal);
	bool isCompositionLoop(Goals::TSubgoal goal);
	Goals::TGoalVec decomposeCached(Goals::TSubgoal goal, bool & fromCache);
	void addToCache(Goals::TSubgoal goal);
};

}
