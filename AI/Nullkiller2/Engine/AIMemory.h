/*
* AIMemory.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#pragma once

#include "../AIUtility.h"
#include "../../../lib/mapObjects/MapObjects.h"

class JsonNode;

namespace NK2AI
{

class AIMemory
{
private:
	std::map<ObjectInstanceID, ObjectInstanceID> oneWayPortalReservations;
	std::map<ObjectInstanceID, int> oneWayPortalLastTraversalDay;
	std::map<ObjectInstanceID, int> oneWayPortalBlockedDay; ///< day on which a hero stayed on the entrance because all exits were blocked
	std::map<ObjectInstanceID, std::pair<ObjectInstanceID, ObjectInstanceID>> oneWayPortalJourneys;
	std::map<ObjectInstanceID, std::set<ObjectInstanceID>> oneWayPortalUnreturnedEntrances;
	std::set<ObjectInstanceID> oneWayPortalsWithKnownReturn;
	std::map<int3, uint64_t> hiddenGuards; ///< strength of armies met in map events or on hidden tiles, which are invisible to players

public:
	std::set<ObjectInstanceID> visitableObjs;
	std::set<ObjectInstanceID> alreadyVisited;
	std::map<TeleportChannelID, std::shared_ptr<TeleportChannel>> knownTeleportChannels;
	std::map<const CGObjectInstance *, const CGObjectInstance *> knownSubterraneanGates;

	void removeFromMemory(const CGObjectInstance * obj);
	void removeFromMemory(ObjectIdRef obj);
	void addSubterraneanGate(const CGObjectInstance * entrance, const CGObjectInstance * exit);
	void addVisitableObject(const CGObjectInstance * obj);
	void markObjectVisited(const CGObjectInstance * obj);
	void markObjectUnvisited(const CGObjectInstance * obj);
	bool wasVisited(const CGObjectInstance * obj) const;
	void removeInvisibleOrDeletedObjects(const CCallback & cc);
	bool reserveOneWayPortal(ObjectInstanceID entrance, ObjectInstanceID hero);
	void clearOneWayPortalReservation(ObjectInstanceID entrance);
	std::optional<ObjectInstanceID> getOneWayPortalReservation(ObjectInstanceID entrance) const;
	void recordOneWayPortalTraversal(ObjectInstanceID entrance, ObjectInstanceID exit, ObjectInstanceID hero, int day);
	bool wasOneWayPortalProbed(ObjectInstanceID entrance) const;
	bool wasOneWayPortalProbedToday(ObjectInstanceID entrance, int day) const;
	void markOneWayPortalBlocked(ObjectInstanceID entrance, int day);
	bool isOneWayPortalBlocked(ObjectInstanceID entrance, int day) const;
	bool hasKnownOneWayPortalReturn(ObjectInstanceID entrance) const;
	bool hasActiveOneWayPortalJourney(ObjectInstanceID entrance) const;
	std::vector<ObjectInstanceID> getUnreturnedOneWayPortalHeroes(ObjectInstanceID entrance) const;
	std::optional<std::pair<ObjectInstanceID, ObjectInstanceID>> getOneWayPortalJourney(ObjectInstanceID hero) const;
	void completeOneWayPortalJourney(ObjectInstanceID hero);
	void removeStaleOneWayPortalJourneys(const CCallback & cc);
	void markOneWayPortalReturn(ObjectInstanceID hero);
	void removeOneWayPortalHero(ObjectInstanceID hero);
	void resetOneWayPortalState();
	void loadOneWayPortalState(const JsonNode & source);
	void saveOneWayPortalState(JsonNode & destination) const;
	void rememberHiddenGuard(const int3 & tile, uint64_t strength);
	void forgetHiddenGuard(const int3 & tile);
	/// Strength of the army known to attack on this tile, 0 if there is none
	uint64_t getHiddenGuardStrength(const int3 & tile) const;
	void loadHiddenGuards(const JsonNode & source);
	void saveHiddenGuards(JsonNode & destination) const;
	// Utility method to reuse code, use visitableIds directly where possible to avoid time-of-check-to-time-of-use (TOCTOU) race condition
	std::vector<const CGObjectInstance *> visitableIdsToObjsVector(const CCallback & cc) const;
	// Utility method to reuse code, use visitableIds directly where possible to avoid time-of-check-to-time-of-use (TOCTOU) race condition
	std::set<const CGObjectInstance *> visitableIdsToObjsSet(const CCallback & cc) const;

private:
	void removeOneWayPortalObject(ObjectInstanceID object);
};

}
