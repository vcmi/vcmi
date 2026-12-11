/*
* Nullkiller.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#pragma once

#include "PriorityEvaluator.h"
#include "FuzzyHelper.h"
#include "Settings.h"
#include "AIMemory.h"
#include "DeepDecomposer.h"
#include "../Analyzers/DangerHitMapAnalyzer.h"
#include "../Analyzers/BuildAnalyzer.h"
#include "../Analyzers/ArmyManager.h"
#include "../Analyzers/HeroManager.h"
#include "../Analyzers/ObjectClusterizer.h"
#include "../Helpers/ArmyFormation.h"

#include "../../../lib/ConditionalWait.h"

class PathfinderCache;

namespace NK2AI
{

const float MIN_PRIORITY = 0.01f;
const float SMALL_SCAN_MIN_PRIORITY = 0.4f;

enum class HeroLockedReason
{
	NOT_LOCKED = 0,

	STARTUP = 1,

	DEFENCE = 2,

	HERO_CHAIN = 3
};

enum class ScanDepth
{
	MAIN_FULL = 0,

	SMALL = 1,

	ALL_FULL = 2
};

struct TaskPlanItem
{
	std::vector<ObjectInstanceID> affectedObjects;
	Goals::TSubgoal task;

	TaskPlanItem(const Goals::TSubgoal& goal);
};

class TaskPlan
{
private:
	std::vector<TaskPlanItem> tasks;

public:
	Goals::TTaskVec getTasks() const;
	void mergeAndFilter(const Goals::TSubgoal& task);
};

enum class TaskFailureAction
{
	TRY_NEXT_TASK,
	REPLAN,
	STOP_TURN
};

TaskFailureAction chooseTaskFailureAction(bool hasAnySuccess, bool hasRemainingTasks, bool canReplan);

class NullkillerTestAccess;

class Nullkiller
{
private:
	friend class NullkillerTestAccess;

	struct FailedHeroPath
	{
		ObjectInstanceID hero;
		int3 destination;
	};

	const CGHeroInstance * activeHero;
	ObjectInstanceID activeHeroID;
	int3 targetTile;
	const CGHeroInstance * activePathHero;
	ObjectInstanceID activePathHeroID;
	int3 activePathDestination;
	ObjectInstanceID targetObject;
	HeroMap<HeroLockedReason> lockedHeroes;
	std::vector<FailedHeroPath> failedHeroPaths;
	std::vector<FailedHeroPath> idleInteractions;
	std::unique_ptr<PathfinderCache> pathfinderCache;
	ScanDepth scanDepth;
	TResources lockedResources;
	// Boat construction may require saving across turns, unlike ordinary one-turn reservations.
	TResources reservedBoatResources;
	TResources nextTurnBoatResources;
	bool useHeroChain;
	bool openMap;
	bool useObjectGraph;
	bool pathfinderInvalidated;
	bool lastTaskFailureHadPath;
	bool lastTaskFailureStalePlan; ///< last task failed because its path was calculated before an earlier task of the pass

public:
	static std::unique_ptr<ObjectGraph> baseGraph;

	std::unique_ptr<DangerHitMapAnalyzer> dangerHitMap;
	std::unique_ptr<BuildAnalyzer> buildAnalyzer;
	std::unique_ptr<ObjectClusterizer> objectClusterizer;
	std::unique_ptr<PriorityEvaluator> priorityEvaluator;
	std::unique_ptr<SharedPool<PriorityEvaluator>> priorityEvaluators;
	std::unique_ptr<AIPathfinder> pathfinder;
	std::atomic_int32_t pathfinderTurnStorageMisses;
	std::unique_ptr<HeroManager> heroManager;
	std::unique_ptr<ArmyManager> armyManager;
	std::unique_ptr<AIMemory> memory;
	std::unique_ptr<FuzzyHelper> dangerEvaluator;
	std::unique_ptr<DeepDecomposer> decomposer;
	std::unique_ptr<ArmyFormation> armyFormation;
	std::unique_ptr<Settings> settings;
	/// Same value as AIGateway->playerID
	PlayerColor playerID;
	AIGateway * aiGw;
	/// Same value as AIGateway->cc
	std::shared_ptr<CCallback> cc;
	std::mutex aiStateMutex;
	mutable ThreadInterruption makingTurnInterruption;

	Nullkiller();
	virtual ~Nullkiller();
	void init(const std::shared_ptr<CCallback> & cbInput, AIGateway * aiGwInput);
	virtual void makeTurn();
	bool updateStateAndExecutePriorityPass(Goals::TGoalVec& tempResults, int passIndex);
	bool isActive(const CGHeroInstance * hero) const { return activeHero == hero; }
	bool isHeroLocked(const CGHeroInstance * hero) const;
	HeroPtr getActiveHero() { return HeroPtr(activeHero, cc.get()); }
	HeroLockedReason getHeroLockedReason(const CGHeroInstance * hero) const;
	int3 getTargetTile() const { return targetTile; }
	/// Whether the hero already failed to get to this tile during the current turn
	bool isDestinationKnownToFail(const ObjectInstanceID & hero, const int3 & tile) const;
	ObjectInstanceID getTargetObject() const { return targetObject; }
	void setTargetObject(int objid) { targetObject = ObjectInstanceID(objid); }
	void setActive(const CGHeroInstance * hero, int3 tile)
	{
		if(hero && !activePathHeroID.hasValue())
		{
			activePathHero = hero;
			activePathHeroID = hero->id;
			activePathDestination = tile;
		}

		activeHero = hero;
		activeHeroID = hero ? hero->id : ObjectInstanceID::NONE;
		targetTile = tile;
	}
	void lockHero(const CGHeroInstance * hero, HeroLockedReason lockReason);
	void unlockHero(const CGHeroInstance * hero);
	bool canReleaseDefenderForTownCapture(const CGHeroInstance * hero, const CGObjectInstance * target, const AIPath & path) const;
	bool arePathHeroesLocked(const AIPath & path, const CGHeroInstance * releasedDefender = nullptr) const;
	/// Records an interaction that left the hero in place; true if it already happened this turn
	bool repeatsIdleInteraction(const CGHeroInstance * hero, const int3 & tile);
	/// Returns true if the server allows swapping garrison and visiting heroes of the town
	bool canSwapGarrisonHero(const CGTownInstance * town) const;
	TResources getFreeResources() const;
	int32_t getFreeGold() const { return getFreeResources()[EGameResID::GOLD]; }
	void lockResources(const TResources & res);
	void reserveBoatResources(const TResources & res);
	void clearBoatResourceReservation();
	bool areBoatResourcesReservedForNextTurn(const TResources & res) const { return nextTurnBoatResources.canAfford(res); }
	const TResources & getLockedResources() const { return lockedResources; }
	ScanDepth getScanDepth() const { return scanDepth; }
	bool isOpenMap() const { return openMap; }
	bool isObjectGraphAllowed() const { return useObjectGraph; }
	void invalidatePathfinderData();
	void invalidateObjectGraph();
	std::shared_ptr<const CPathsInfo> getPathsInfo(const CGHeroInstance * h) const;
	void invalidatePaths();
	HeroMap<HeroRole> getHeroesForPathfinding() const;

private:
	void resetState();
	void updateState();
	void reserveRequiredTownDefenders();
	const CGHeroInstance * findRequiredTownDefender(const CGTownInstance * town) const;
	void decompose(Goals::TGoalVec & results, const Goals::TSubgoal& behavior, int decompositionMaxDepth) const;
	Goals::TTask choseBestTask(Goals::TGoalVec & tasks) const;
	using EvaluationContextMap = std::map<const Goals::AbstractGoal *, EvaluationContext>;
	EvaluationContextMap buildEvaluationContexts(const Goals::TGoalVec & tasks) const;
	Goals::TTaskVec buildPlanAndFilter(
		Goals::TGoalVec & tasks,
		const EvaluationContextMap & evaluationContexts,
		int priorityTier) const;
	bool executeTask(const Goals::TTask & task);
	bool areAffectedObjectsPresent(const Goals::TTask & task) const;
	HeroRole getTaskRole(const Goals::TTask & task) const;
	std::vector<const CGHeroInstance *> getTaskHeroes(const Goals::TTask & task) const;
	void lockTaskHeroes(const Goals::TTask & task, HeroLockedReason lockReason);
	void resetTaskExecutionContext();
	bool rememberActivePathFailure();
	bool isPathKnownToFail(const AIPathNodeInfo & node) const;
	bool hasUnlockedHeroWithMovement() const;
	void tracePlayerStatus(bool beginning) const;
};

}
