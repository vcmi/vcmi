/*
 * VisitActivities.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "Activity.h"

#include "../../lib/json/JsonNode.h"

class CGTownInstance;

/// Common base for activities that run an object's interaction with a hero: a visit to a
/// map object, a walk through a town's buildings. Holds what the interaction needs to hand
/// results back to the object, not what identifies a visit - only a map object visit makes
/// that object busy.
class ObjectInteractionActivity : public Activity
{
protected:
	ObjectInteractionActivity(CGameHandler * owner, const CGHeroInstance * Hero, ActivityType type);
	ObjectInteractionActivity(CGameHandler * owner, ActivityType type);

public:
	/// Hero whose interaction is running now. A town walks several heroes through its
	/// buildings, so this changes as the routine advances.
	ObjectInstanceID visitingHero;

	/// The object's own record of where its interaction stopped, handed back to it once the
	/// activity that suspended the interaction finishes. Opaque to the server.
	JsonNode visitState;

	bool blocksPack(const CPackForServer * pack) const final;
	std::string toString() const override;

	template <typename Handler> void serialize(Handler & h)
	{
		h & static_cast<Activity &>(*this);
		h & visitingHero;
		h & visitState;
	}
};

/// Hero visit to a map object: starts the visit and waits for the object. One of these makes
/// its object busy, so at most one exists per object and per hero.
class MapObjectVisitActivity final : public ObjectInteractionActivity, public IRoutine
{
	bool started = false;

	void startVisit();
	void notifyVisitStarted() const;

public:
	static constexpr ActivityType TYPE = ActivityType::MapObjectVisit;

	ObjectInstanceID visitedObject;
	bool removeObjectAfterVisit;

	MapObjectVisitActivity(CGameHandler * owner, const CGObjectInstance * Obj, const CGHeroInstance * Hero);
	/// For deserialization only
	explicit MapObjectVisitActivity(CGameHandler * owner);

	IRoutine * asRoutine() final { return this; }
	StepResult advance() final;
	void onChildCompleted(const ActivityPtr & child) final;
	void onAdded() final;
	void onRemoval() final;
	void onLoaded() final;

	template <typename Handler> void serialize(Handler & h)
	{
		h & static_cast<ObjectInteractionActivity &>(*this);
		h & started;
		h & visitedObject;
		h & removeObjectAfterVisit;
	}
};

/// Visits a list of hero/building pairs one at a time. A building may open a dialog or
/// start a battle, which suspends the routine until it finishes.
class TownBuildingVisitActivity final : public ObjectInteractionActivity, public IRoutine
{
	struct BuildingVisit
	{
		ObjectInstanceID hero;
		BuildingID building;

		template <typename Handler> void serialize(Handler & h)
		{
			h & hero;
			h & building;
		}
	};

	std::vector<BuildingVisit> visits;

	uint32_t cursor = 0; ///< index of the next pair to visit

	/// Town whose buildings are being walked. Not a visited object: entering the town is a
	/// separate MapObjectVisitActivity, and a building may also be visited from the town
	/// screen with no such visit around.
	ObjectInstanceID town;

	/// Building whose visit is in progress. Activities above belong to the building and
	/// not to the town, so results are reported to the building.
	BuildingID visitedBuilding;

public:
	static constexpr ActivityType TYPE = ActivityType::TownBuildingVisit;

	TownBuildingVisitActivity(CGameHandler * owner, const CGTownInstance * Obj, std::vector<const CGHeroInstance *> heroes, std::vector<BuildingID> buildingToVisit);
	/// For deserialization only
	explicit TownBuildingVisitActivity(CGameHandler * owner);

	IRoutine * asRoutine() final { return this; }
	StepResult advance() final;
	void onChildCompleted(const ActivityPtr & child) final;

	template <typename Handler> void serialize(Handler & h)
	{
		h & static_cast<ObjectInteractionActivity &>(*this);
		h & visits;
		h & cursor;
		h & town;
		h & visitedBuilding;
	}
};

/// Visit to a town by heroes that are already inside, one at a time. Unlike on entering the town,
/// other heroes can still visit it and map scripts are not triggered, since player may repeat this freely.
class TownVisitActivity final : public ObjectInteractionActivity, public IRoutine
{
	ObjectInstanceID town;
	std::vector<ObjectInstanceID> heroes;

	uint32_t cursor = 0; ///< index of the next hero

public:
	static constexpr ActivityType TYPE = ActivityType::TownVisit;

	TownVisitActivity(CGameHandler * owner, const CGTownInstance * Obj, const std::vector<const CGHeroInstance *> & visitors);
	/// For deserialization only
	explicit TownVisitActivity(CGameHandler * owner);

	IRoutine * asRoutine() final { return this; }
	StepResult advance() final;
	void onChildCompleted(const ActivityPtr & child) final;

	template <typename Handler> void serialize(Handler & h)
	{
		h & static_cast<ObjectInteractionActivity &>(*this);
		h & town;
		h & heroes;
		h & cursor;
	}
};

/// Runs what happens at the start of a player's turn, in order: the pause that the player
/// has to accept, then the scenario and town events of the day. Done in one routine, since
/// separately added activities would run in reverse order.
class TurnStartRoutine final : public Activity, public IRoutine
{
	bool eventsHandled = false;

	/// Pause that ends when the player accepts the start of their turn. Null when turn
	/// timers are off, and for an AI.
	ActivityPtr turnPause;

public:
	static constexpr ActivityType TYPE = ActivityType::TurnStart;

	TurnStartRoutine(CGameHandler * owner, PlayerColor player, ActivityPtr turnPause);
	/// For deserialization only
	explicit TurnStartRoutine(CGameHandler * owner);

	IRoutine * asRoutine() final { return this; }
	StepResult advance() final;

	/// turnPause is not stored, since it is always empty once turn-start events run
	template <typename Handler> void serialize(Handler & h)
	{
		h & static_cast<Activity &>(*this);
		h & eventsHandled;
	}
};
