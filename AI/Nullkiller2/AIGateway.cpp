/*
 * AIGateway.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/battle/CombatValue.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/AsyncRunner.h"
#include "../../lib/UnlockGuard.h"
#include "../../lib/StartInfo.h"
#include "../../lib/battle/CPlayerBattleCallback.h"
#include "../../lib/entities/artifact/ArtifactUtils.h"
#include "../../lib/entities/artifact/CArtifact.h"
#include "../../lib/entities/building/CBuilding.h"
#include "../../lib/mapObjects/MapObjects.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/mapObjects/ObjectTemplate.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapping/CMapHeader.h"
#include "../../lib/mapping/TerrainTile.h"
#include "../../lib/pathfinder/CPathfinder.h"
#include "../../lib/pathfinder/PathfinderOptions.h"
#include "../../lib/CConfigHandler.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/gameState/UpgradeInfo.h"
#include "../../lib/serializer/CTypeList.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/networkPacks/PacksForClientBattle.h"
#include "../../lib/networkPacks/PacksForServer.h"
#include "../../lib/networkPacks/StackLocation.h"
#include "../../lib/battle/BattleStateInfoForRetreat.h"
#include "../../lib/battle/BattleInfo.h"
#include "../../lib/CPlayerState.h"

#include "AIGateway.h"
#include "Goals/Goals.h"

namespace NK2AI
{

AIGateway::AIGateway()
	:status(this)
{
	LOG_TRACE(logAi);
	destinationTeleport = ObjectInstanceID();
	destinationTeleportPos = int3(-1);
	nullkiller.reset(new Nullkiller());
	asyncTasks = std::make_unique<AsyncRunner>();
}

AIGateway::~AIGateway()
{
	LOG_TRACE(logAi);
	finish();
	nullkiller.reset();
}

void AIGateway::availableCreaturesChanged(const CGDwelling * town)
{
	LOG_TRACE(logAi);
}

void AIGateway::heroMoved(const TryMoveHero & details, bool verbose)
{
	LOG_TRACE(logAi);
	status.recordMovementResult(details);

	const auto hero = cc->getHero(details.id);
	if(!hero)
		validateObject(ObjectIdRef(details.id, cc.get())); //enemy hero may have left visible area

	nullkiller->invalidatePathfinderData();

	const int3 from = hero ? hero->convertToVisitablePos(details.start) : (details.start - int3(0,1,0));
	const int3 to   = hero ? hero->convertToVisitablePos(details.end)   : (details.end   - int3(0,1,0));

	//enemy hero may move from or to tile that we don't see
	const auto fromObjects = cc->isVisible(from) ? cc->getVisitableObjs(from) : std::vector<const CGObjectInstance *>();
	const auto toObjects = cc->isVisible(to) ? cc->getVisitableObjs(to) : std::vector<const CGObjectInstance *>();
	const CGObjectInstance * o1 = vstd::frontOrNull(fromObjects);
	const CGObjectInstance * o2 = vstd::frontOrNull(toObjects);

	if(details.result == TryMoveHero::TELEPORTATION)
	{
		const auto * oneWayEntrance = findObjectOfType(fromObjects, Obj::MONOLITH_ONE_WAY_ENTRANCE);
		const auto * oneWayExit = findObjectOfType(toObjects, Obj::MONOLITH_ONE_WAY_EXIT);

		if(hero && hero->getOwner() == playerID && oneWayEntrance && oneWayExit)
		{
			nullkiller->memory->recordOneWayPortalTraversal(
				oneWayEntrance->id,
				oneWayExit->id,
				hero->id,
				cc->getCalendar().getCurrentDay());
			nullkiller->invalidatePaths();
		}

		auto t1 = dynamic_cast<const CGTeleport *>(o1);
		auto t2 = dynamic_cast<const CGTeleport *>(o2);
		if(t1 && t2)
		{
			if(cc->isTeleportChannelBidirectional(t1->channel))
			{
				if(o1->ID == Obj::SUBTERRANEAN_GATE && o1->ID == o2->ID) // We need to only add subterranean gates in knownSubterraneanGates. Used for features not yet ported to use teleport channels
				{
					nullkiller->memory->addSubterraneanGate(o1, o2);
				}
			}
		}
	}
	else if(details.result == TryMoveHero::EMBARK && hero)
	{
		//make sure AI not attempt to visit used boat
		validateObject(hero->getBoat());
	}
	else if(details.result == TryMoveHero::DISEMBARK && o1)
	{
		auto boat = dynamic_cast<const CGBoat *>(o1);
		if(boat)
			memorizeVisitableObj(boat, nullkiller->memory, nullkiller->dangerHitMap, playerID, cc);
	}

	if(hero && hero->getOwner() == playerID)
	{
		if(const auto journey = nullkiller->memory->getOneWayPortalJourney(hero->id))
		{
			const auto * exit = cc->tryGetObj(journey->second);
			if(exit && from == exit->visitablePos() && to != from)
			{
				nullkiller->memory->completeOneWayPortalJourney(hero->id);
				logAi->debug(
					"Hero %s completed the landing from one-way portal %d",
					hero->getNameTextID(),
					journey->first.getNum());
			}
		}
	}
}

void AIGateway::heroInGarrisonChange(const CGTownInstance * town)
{
	LOG_TRACE(logAi);
}

void AIGateway::centerView(int3 pos, int focusTime)
{
	LOG_TRACE_PARAMS(logAi, "focusTime '%i'", focusTime);
}

void AIGateway::artifactMoved(const ArtifactLocation & src, const ArtifactLocation & dst)
{
	LOG_TRACE(logAi);
}

void AIGateway::artifactAssembled(const ArtifactLocation & al)
{
	LOG_TRACE(logAi);
}

void AIGateway::showTavernWindow(const CGObjectInstance * object, const CGHeroInstance * visitor, QuestionID questionID)
{
	LOG_TRACE(logAi);
	status.addQuestion(questionID, "TavernWindow");
	executeActionAsync("showTavernWindow", [this, questionID](){ answerQuestion(questionID, 0); });
}

void AIGateway::showThievesGuildWindow(const CGObjectInstance * obj)
{
	LOG_TRACE(logAi);
}

void AIGateway::playerBlocked(int reason, bool start)
{
	LOG_TRACE_PARAMS(logAi, "reason '%i', start '%i'", reason % start);
	if(start && reason == PlayerBlocked::UPCOMING_BATTLE)
		status.setBattle(UPCOMING_BATTLE);

	if(reason == PlayerBlocked::ONGOING_MOVEMENT)
		status.setMove(start);
}

void AIGateway::showPuzzleMap()
{
	LOG_TRACE(logAi);
}

void AIGateway::showShipyardDialog(const IShipyard * obj)
{
	LOG_TRACE(logAi);
}

void AIGateway::gameOver(PlayerColor player, const EVictoryLossCheckResult & victoryLossCheckResult)
{
	LOG_TRACE_PARAMS(logAi, "victoryLossCheckResult '%s'", victoryLossCheckResult.messageToSelf.toString(LIBRARY->staticTexts()));
	logAi->debug("Player %d (%s): I heard that player %d (%s) %s.", playerID, playerID.toString(), player, player.toString(), (victoryLossCheckResult.victory() ? "won" : "lost"));

	// some whitespace to flush stream
	logAi->debug(std::string(200, ' '));

	if(player == playerID)
	{
		if(victoryLossCheckResult.victory())
		{
			logAi->debug("AIGateway: Player %d (%s) won. I won! Incredible!", player, player.toString());
			logAi->debug("Turn nr %d", cc->getCalendar().getCurrentDay());
		}
		else
		{
			logAi->debug("AIGateway: Player %d (%s) lost. It's me. What a disappointment! :(", player, player.toString());
		}

		nullkiller->makingTurnInterruption.interruptThread();
	}
}

void AIGateway::artifactPut(const ArtifactLocation & al)
{
	LOG_TRACE(logAi);
}

void AIGateway::artifactRemoved(const ArtifactLocation & al)
{
	LOG_TRACE(logAi);
}

void AIGateway::artifactDisassembled(const ArtifactLocation & al)
{
	LOG_TRACE(logAi);
}

void AIGateway::heroVisit(const CGHeroInstance * visitor, const CGObjectInstance * visitedObj, bool start)
{
	LOG_TRACE_PARAMS(logAi, "start '%i'; obj '%s'", start % (visitedObj ? visitedObj->getObjectNameTextID() : std::string("n/a")));

	if(start)
		questsOfferedThisVisit.clear();

	if(start && visitedObj) //we can end visit with null object, anyway
	{
		nullkiller->memory->markObjectVisited(visitedObj);
		nullkiller->objectClusterizer->invalidate(visitedObj->id);
	}

	status.heroVisit(visitedObj, start);
}

void AIGateway::availableArtifactsChanged(const CGBlackMarket * bm)
{
	LOG_TRACE(logAi);
}

void AIGateway::heroVisitsTown(const CGHeroInstance * hero, const CGTownInstance * town)
{
	LOG_TRACE(logAi);
}

void AIGateway::tileHidden(const FowTilesType & pos)
{
	LOG_TRACE(logAi);

	nullkiller->memory->removeInvisibleOrDeletedObjects(*cc);
}

void AIGateway::tileRevealed(const FowTilesType & pos)
{
	LOG_TRACE(logAi);

	for(int3 tile : pos)
	{
		// enemy met there while the tile was hidden is now either visible or gone
		nullkiller->memory->forgetHiddenGuard(tile);

		for(const CGObjectInstance * obj : cc->getVisitableObjs(tile))
			memorizeVisitableObj(obj, nullkiller->memory, nullkiller->dangerHitMap, playerID, cc);
	}

	if (nullkiller->settings->isUpdateHitmapOnTileReveal() && !pos.empty())
		nullkiller->dangerHitMap->resetTileOwners();
}

void AIGateway::heroExchangeStarted(ObjectInstanceID hero1, ObjectInstanceID hero2, QuestionID question)
{
	LOG_TRACE(logAi);
	auto firstHero = cc->getHero(hero1);
	auto secondHero = cc->getHero(hero2);

	status.addQuestion(
		question,
		boost::str(
			boost::format("Exchange between heroes %s (%d) and %s (%d)") % firstHero->getNameTextID() % firstHero->tempOwner
			% secondHero->getNameTextID() % secondHero->tempOwner
		)
	);

	executeActionAsync(
		"heroExchangeStarted",
		[this, firstHero, secondHero, question]()
		{
			auto transferFrom2to1 = [this](const CGHeroInstance * h1, const CGHeroInstance * h2) -> void
			{
				this->pickBestCreatures(h1, h2);
				pickBestArtifacts(cc, h1, h2);
			};

			//Do not attempt army or artifacts exchange if we visited ally player
			//Visits can still be useful if hero have skills like Scholar
			if(firstHero->tempOwner != secondHero->tempOwner)
			{
				logAi->debug("Heroes owned by different players. Do not exchange army or artifacts.");
			}
			else
			{
				if(nullkiller->isActive(firstHero))
					transferFrom2to1(secondHero, firstHero);
				else
					transferFrom2to1(firstHero, secondHero);
			}

			answerQuestion(question, 0);
		}
	);
}

void AIGateway::heroExperienceChanged(const CGHeroInstance * hero, si64 val)
{
	LOG_TRACE_PARAMS(logAi, "val '%i'", val);
}

void AIGateway::heroPrimarySkillChanged(const CGHeroInstance * hero, PrimarySkill which, si64 val)
{
	LOG_TRACE_PARAMS(logAi, "which '%i', val '%i'", which.getNum() % val);
}

void AIGateway::showRecruitmentDialog(const CGDwelling * dwelling, const CArmedInstance * dst, int level, QuestionID questionID)
{
	LOG_TRACE_PARAMS(logAi, "level '%i'", level);
	status.addQuestion(questionID, "RecruitmentDialog");

	executeActionAsync("showRecruitmentDialog", [this, dwelling, dst, questionID](){
		recruitCreatures(dwelling, dst);
		answerQuestion(questionID, 0);
	});
}

void AIGateway::heroMovePointsChanged(const CGHeroInstance * hero)
{
	LOG_TRACE(logAi);
}

void AIGateway::garrisonsChanged(ObjectInstanceID id1, ObjectInstanceID id2)
{
	LOG_TRACE(logAi);
}

void AIGateway::newObject(const CGObjectInstance * obj)
{
	LOG_TRACE(logAi);
	nullkiller->invalidatePathfinderData();
	if(obj->isVisitable())
		memorizeVisitableObj(obj, nullkiller->memory, nullkiller->dangerHitMap, playerID, cc);
}

//to prevent AI from accessing objects that got deleted while they became invisible (Cover of Darkness, enemy hero moved etc.) below code allows AI to know deletion of objects out of sight
//see: RemoveObject::applyFirstCl, to keep AI "not cheating" do not use advantage of this and use this function just to prevent crashes
void AIGateway::objectRemoved(const CGObjectInstance * obj, const PlayerColor & initiator)
{
	LOG_TRACE(logAi);
	if(!nullkiller) // crash protection
		return;

	nullkiller->memory->removeFromMemory(obj);
	nullkiller->objectClusterizer->onObjectRemoved(obj->id);

	if(nullkiller->baseGraph && nullkiller->isObjectGraphAllowed())
	{
		nullkiller->baseGraph->removeObject(obj, *nullkiller->cc);
	}

	if(obj->ID == Obj::HERO && obj->tempOwner == playerID)
	{
		lostHero(HeroPtr(cc->getHero(obj->id), cc.get())); //we can promote, since objectRemoved is called just before actual deletion
	}

	if(obj->ID == Obj::HERO && cc->getPlayerRelations(obj->tempOwner, playerID) == PlayerRelations::ENEMIES)
		nullkiller->dangerHitMap->resetHitmap();

	if(obj->ID == Obj::TOWN)
		nullkiller->dangerHitMap->resetTileOwners();
}

void AIGateway::showHillFortWindow(const CGObjectInstance * object, const CGHeroInstance * visitor)
{
	LOG_TRACE(logAi);
}

void AIGateway::playerBonusChanged(const Bonus & bonus, bool gain)
{
	LOG_TRACE_PARAMS(logAi, "gain '%i'", gain);
}

void AIGateway::heroCreated(const CGHeroInstance * h)
{
	LOG_TRACE(logAi);
	nullkiller->invalidatePathfinderData(); // new hero needs to look around
}

void AIGateway::advmapSpellCast(const CGHeroInstance * caster, SpellID spellID)
{
	LOG_TRACE_PARAMS(logAi, "spellID '%i", spellID);
}

void AIGateway::showInfoDialog(EInfoWindowMode type, const std::string & text, const std::vector<Component> & components, int soundID)
{
	LOG_TRACE_PARAMS(logAi, "soundID '%i'", soundID);
}

void AIGateway::playerEndsTurn(PlayerColor player)
{
	if(player == playerID)
		status.madeTurn();
}

void AIGateway::requestRealized(PackageApplied * pa)
{
	LOG_TRACE(logAi);
	if(pa->packType == CTypeList::getInstance().getTypeID<CastAdvSpell>(nullptr))
		lastAdventureCastSucceeded = pa->result;

	if(pa->packType == CTypeList::getInstance().getTypeID<EndTurn>(nullptr))
		lastEndTurnRejected = !pa->result;

	if(pa->packType == CTypeList::getInstance().getTypeID<QuestionAnswer>(nullptr))
	{
		status.receivedAnswerConfirmation(pa->requestID, pa->result);
	}
}

void AIGateway::receivedResource()
{
	LOG_TRACE(logAi);
}

void AIGateway::showUniversityWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID)
{
	LOG_TRACE(logAi);

	status.addQuestion(questionID, "UniversityWindow");
	executeActionAsync("showUniversityWindow", [this, questionID](){ answerQuestion(questionID, 0); });
}

void AIGateway::heroManaPointsChanged(const CGHeroInstance * hero)
{
	LOG_TRACE(logAi);
}

void AIGateway::heroSecondarySkillChanged(const CGHeroInstance * hero, int which, int val)
{
	LOG_TRACE_PARAMS(logAi, "which '%d', val '%d'", which % val);
}

void AIGateway::battleResultsApplied()
{
	LOG_TRACE(logAi);
	assert(status.getBattle() == ENDING_BATTLE);
}

void AIGateway::battleEnded()
{
	LOG_TRACE(logAi);
	assert(status.getBattle() == ENDING_BATTLE);
	status.setBattle(NO_BATTLE);
}

void AIGateway::beforeObjectPropertyChanged(const SetObjectProperty * sop)
{

}


void AIGateway::objectPropertyChanged(const SetObjectProperty * sop)
{
	LOG_TRACE(logAi);
	if(sop->what == ObjProperty::OWNER)
	{
		auto relations = cc->getPlayerRelations(playerID, sop->identifier.as<PlayerColor>());
		auto obj = cc->tryGetObj(sop->id);

		if(!nullkiller) // crash protection
			return;

		if(obj)
		{
			if(relations == PlayerRelations::ENEMIES)
			{
				//we want to visit objects owned by oppponents
				//addVisitableObj(obj); // TODO: Remove once save compatibility broken. In past owned objects were removed from this set
				nullkiller->memory->markObjectUnvisited(obj);
			}
			else if(relations == PlayerRelations::SAME_PLAYER && obj->ID == Obj::TOWN)
			{
				// reevaluate defence for a new town
				nullkiller->dangerHitMap->resetHitmap();
			}
		}
	}
}

void AIGateway::buildChanged(const CGTownInstance * town, BuildingID buildingID, int what)
{
	LOG_TRACE_PARAMS(logAi, "what '%i'", what);
}

void AIGateway::heroBonusChanged(const CGHeroInstance * hero, const Bonus & bonus, bool gain)
{
	LOG_TRACE_PARAMS(logAi, "gain '%i'", gain);
}

void AIGateway::showMarketWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID)
{
	LOG_TRACE(logAi);
	status.addQuestion(questionID, "MarketWindow");
	executeActionAsync("showMarketWindow", [this, questionID](){ answerQuestion(questionID, 0); });
}

void AIGateway::showWorldViewEx(const std::vector<ObjectPosInfo> & objectPositions, bool showTerrain)
{
	//TODO: AI support for ViewXXX spell
	LOG_TRACE(logAi);
}

std::optional<BattleAction> AIGateway::makeSurrenderRetreatDecision(const BattleID & battleID, const BattleStateInfoForRetreat & battleState)
{
	LOG_TRACE(logAi);

	if(battleState.canFlee && battleState.isStalemate())
		return BattleAction::makeRetreat(battleState.ourSide);

	if(battleState.ourHero && battleState.ourHero->patrol.patrolling)
	{
		return std::nullopt;
	}

	double ourStrength = battleState.getOurStrength();
	double fightRatio = ourStrength / (double)battleState.getEnemyStrength();

	if(ourStrength < nullkiller->settings->getRetreatThresholdAbsolute() && fightRatio < nullkiller->settings->getRetreatThresholdRelative() && battleState.canFlee && canRetreatFromBattle(battleID, battleState.ourHero))
	{
		return BattleAction::makeRetreat(battleState.ourSide);
	}

	return std::nullopt;
}

bool AIGateway::canRetreatFromBattle(const BattleID & battleID, const CGHeroInstance * hero) const
{
	if(!hero)
		return false;

	// retreating hero can only be rehired in a tavern. Besieged town will be lost, so it does not count
	const CGTownInstance * besiegedTown = cc->getBattle(battleID)->battleGetDefendedTown();
	bool hasTavern = false;
	for(const auto * town : cc->getTownsInfo())
		if(town != besiegedTown && town->hasBuilt(BuildingID::TAVERN))
			hasTavern = true;

	if(!hasTavern)
		return false;

	// do not retreat if losing this hero may cause victory or defeat of any player, e.g. "defeat hero X" victory condition
	bool heroIsObjective = false;
	for(const auto & event : cc->getMapHeader()->triggeredEvents)
	{
		event.trigger.morph([hero, &heroIsObjective](const EventCondition & condition) -> EventExpression::Variant
		{
			if(condition.objectID == hero->id)
				heroIsObjective = true;
			return condition;
		});
	}

	return !heroIsObjective;
}


void AIGateway::initGameInterface(std::shared_ptr<Environment> env, std::shared_ptr<CCallback> callback)
{
	LOG_TRACE(logAi);
	cbc = callback;
	cc = callback;
	this->env = env;
	playerID = cc->getPlayerID().value();
	cc->waitTillRealize = true;

	nullkiller->init(callback, this);
	const JsonNode & storedMemory = (*cc->getPlayerState(playerID)->playerLocalSettings)["nullkiller2"];
	nullkiller->memory->loadOneWayPortalState(storedMemory["oneWayPortals"]);
	nullkiller->memory->loadHiddenGuards(storedMemory["hiddenGuards"]);
	nullkiller->memory->removeStaleOneWayPortalJourneys(*cc);
	memorizeVisitableObjs(nullkiller->memory, nullkiller->dangerHitMap, playerID, cc);
}

void AIGateway::saveMemory()
{
	const JsonNode & storedState = *cc->getPlayerState(playerID)->playerLocalSettings;
	JsonNode localState = storedState;
	nullkiller->memory->saveOneWayPortalState(localState["nullkiller2"]["oneWayPortals"]);
	nullkiller->memory->saveHiddenGuards(localState["nullkiller2"]["hiddenGuards"]);
	if(localState != storedState)
		cc->saveLocalState(localState);
}

void AIGateway::yourTurn(QuestionID questionID)
{
	LOG_TRACE_PARAMS(logAi, "questionID '%i'", questionID);
	nullkiller->invalidatePathfinderData();
	status.addQuestion(questionID, "YourTurn");
	executeActionAsync("yourTurn", [this, questionID](){ answerQuestion(questionID, 0); });
	status.startedTurn();

	nullkiller->makingTurnInterruption.reset();

	asyncTasks->run([this]()
	{
		ScopedThreadName guard("NK2AI::AIGateway::makingTurn");
		status.waitTillFree();
		makeTurn();
	});
}

void AIGateway::heroGotLevel(const CGHeroInstance * hero, PrimarySkill pskill, const std::vector<SecondarySkill> & skills, bool moreLevelsFollow, QuestionID questionID)
{
	LOG_TRACE_PARAMS(logAi, "questionID '%i'", questionID);
	status.addQuestion(questionID, boost::str(boost::format("Hero %s got level %d") % hero->getNameTextID() % hero->level));
	HeroPtr heroPtr(hero, cc.get());

	executeActionAsync("heroGotLevel", [this, heroPtr, skills, questionID]()
	{
		int sel = 0;

		if(heroPtr.isVerified())
		{
			std::unique_lock lockGuard(nullkiller->aiStateMutex);
			nullkiller->heroManager->update();
			sel = nullkiller->heroManager->selectBestSkillIndex(heroPtr, skills);
		}

		answerQuestion(questionID, sel);
	});
}

void AIGateway::commanderGotLevel(const CCommanderInstance * commander, std::vector<ui32> skills, bool moreLevelsFollow, QuestionID questionID)
{
	LOG_TRACE_PARAMS(logAi, "questionID '%i'", questionID);
	status.addQuestion(questionID, boost::str(boost::format("Commander %s of %s got level %d") % commander->name % commander->getArmy()->nodeName() % (int)commander->level));
	executeActionAsync("commanderGotLevel", [this, questionID](){ answerQuestion(questionID, 0); });
}

void AIGateway::showBlockingDialog(const std::string & text, const std::vector<Component> & components, QuestionID questionID, const int soundID, bool selection, bool cancel, bool safeToAutoaccept)
{
	LOG_TRACE_PARAMS(logAi, "text '%s', questionID '%i', soundID '%i', selection '%i', cancel '%i', autoaccept '%i'", text % questionID % soundID % selection % cancel % safeToAutoaccept);
	status.addQuestion(questionID, boost::str(boost::format("Blocking dialog question with %d components - %s")
									  % components.size() % text));

	auto heroPtr = nullkiller->getActiveHero();
	auto target = nullkiller->getTargetTile();

	if(!selection && cancel)
	{
		// Capture the visit that opened this dialog before handing it to the async task.
		auto visitedObjectID = status.getCurrentVisitedObject();

		// two repeatable quests of one seer, one taking what the other gives, would be offered in turns forever
		std::string questOfferedAgainBy;
		if(const auto * visitedObject = cc->tryGetObj(visitedObjectID); visitedObject && visitedObject->asQuestSource())
		{
			const Quest * quest = visitedObject->asQuestSource()->getActiveQuest();
			if(quest && !questsOfferedThisVisit.insert(quest).second)
				questOfferedAgainBy = visitedObject->getObjectNameTextID();
		}

		executeActionAsync("showBlockingDialog", [this, heroPtr, target, questionID, visitedObjectID, questOfferedAgainBy]()
		{
			if(!questOfferedAgainBy.empty())
			{
				logAi->debug("Declining quest offered again during the same visit to %s", questOfferedAgainBy);
				answerQuestion(questionID, 0);
				return;
			}

			//yes&no -> always answer yes, we are a brave AI :)
			bool answer = true;
			// target tile is irrelevant for dialogs that are not caused by object visit, e.g. commander resurrection
			std::vector<const CGObjectInstance *> objects;
			if(visitedObjectID.hasValue() && target.isValid() && cc->isVisible(target))
				objects = cc->getVisitableObjs(target);

			if(heroPtr.isVerified() && !objects.empty())
			{
				auto topObj = objects.front()->id == heroPtr->id ? objects.back() : objects.front();
				auto objType = topObj->ID; // top object should be our hero
				auto goalObjectID = nullkiller->getTargetObject();
				auto danger = nullkiller->dangerEvaluator->evaluateDanger(target, heroPtr.get());
				auto ratio = static_cast<float>(danger) / heroPtr->estimateHeroCombatValue();

				answer = true;

				if(topObj->id != goalObjectID && nullkiller->dangerEvaluator->evaluateDanger(topObj) > 0)
				{
					// no if we do not aim to visit this object
					answer = false;
				}

				const auto * visitedObject = cc->tryGetObj(visitedObjectID);
				logAi->trace("Question hook: visiting %s by %s; target %s danger ratio %f",
					visitedObject ? visitedObject->getObjectNameTextID() : "unknown",
					heroPtr.nameOrDefault(), target.toString(), ratio);

				if(cc->tryGetObj(goalObjectID))
				{
					logAi->trace("AI expected %s", cc->tryGetObj(goalObjectID)->getObjectNameTextID());
				}

				if(objType == Obj::BORDERGUARD || objType == Obj::QUEST_GUARD)
				{
					answer = true;
				}
				else if(objType == Obj::ARTIFACT || objType == Obj::RESOURCE)
				{
					bool dangerUnknown = danger == 0;
					bool dangerTooHigh = ratio * nullkiller->settings->getSafeAttackRatio() > 1;

					// unguarded artifact has no danger to evaluate, its price is checked in shouldVisit
					const auto * artifact = dynamic_cast<const CGArtifact *>(topObj);
					bool offeredForPrice = artifact && !artifact->getPickupPrice().empty();

					answer = offeredForPrice || (!dangerUnknown && !dangerTooHigh);
				}
			}

			answerQuestion(questionID, answer ? 1 : 0);
		});

		return;
	}

	executeActionAsync("showBlockingDialog", [this, selection, components, heroPtr, questionID]()
	{
		int sel = 0;

		if(selection) // select the last component; they are indexed in range [1, size]
			sel = components.size();
		{
				std::unique_lock mxLock(nullkiller->aiStateMutex);

				// TODO: Find better way to understand it is Chest of Treasures
				if(heroPtr.isVerified()
					&& components.size() == 2
					&& components.front().type == ComponentType::RESOURCE
					&& (nullkiller->heroManager->getHeroRoleOrDefault(heroPtr) != HeroRole::MAIN
						|| nullkiller->buildAnalyzer->isGoldPressureOverMax()))
				{
					sel = 1;
				}
		}

		answerQuestion(questionID, sel);
	});
}

void AIGateway::showTeleportDialog(const CGHeroInstance * hero, TeleportChannelID channel, TTeleportExitsList exits, bool impassable, QuestionID questionID)
{
	status.addQuestion(questionID, boost::str(boost::format("Teleport dialog question with %d exits") % exits.size()));

	int chosenExit = -1;
	if(impassable)
	{
		nullkiller->memory->knownTeleportChannels[channel]->passability = TeleportChannel::IMPASSABLE;
	}
	else if(destinationTeleport != ObjectInstanceID() && destinationTeleportPos.isValid())
	{
		auto neededExit = std::make_pair(destinationTeleport, destinationTeleportPos);
		if(vstd::contains(exits, neededExit))
			chosenExit = vstd::find_pos(exits, neededExit);
		else
		{
			// planned tile of a multi-tile exit may be occupied by now, any other tile of it is still better than a random exit
			auto sameExit = std::find_if(exits.begin(), exits.end(), [this](const auto & exit){ return exit.first == destinationTeleport; });
			if(sameExit != exits.end())
				chosenExit = std::distance(exits.begin(), sameExit);
		}
	}

	for(auto exit : exits)
	{
		if(status.channelProbing() && exit.first == destinationTeleport)
		{
			chosenExit = vstd::find_pos(exits, exit);
			break;
		}
		else
		{
			// TODO: Implement checking if visiting that teleport will uncovert any FoW
			// So far this is the best option to handle decision about probing
			// exploration targets exits with hidden tile, which a partially visible exit object may still have;
			// whirlpools are excluded since every probe through them costs units
			auto obj = cc->tryGetObj(exit.first);
			const bool exitTileHidden = obj && obj->ID != Obj::WHIRLPOOL && !cc->isVisible(obj->visitablePos());

			// enemy that already killed a hero there is likely to kill this one too
			if(!isSafeToVisit(hero, nullkiller->memory->getHiddenGuardStrength(exit.second), nullkiller->settings->getSafeAttackRatio()))
				continue;

			if((obj == nullptr || exitTileHidden) && !vstd::contains(teleportChannelProbingList, exit.first))
			{
				if(exit.first != destinationTeleport)
					teleportChannelProbingList.push_back(exit.first);
			}
		}
	}

	executeActionAsync("showTeleportDialog", [this, questionID, chosenExit]()
	{
		answerQuestion(questionID, chosenExit);
	});
}

void AIGateway::showGarrisonDialog(const CArmedInstance * up, const CGHeroInstance * down, QuestionID questionID, const MetaString & customTitle)
{
	LOG_TRACE_PARAMS(logAi, "questionID '%i'", questionID);
	std::string s1 = up->nodeName();
	std::string s2 = down->nodeName();

	status.addQuestion(questionID, boost::str(boost::format("Garrison dialog with %s and %s") % s1 % s2));

	//you can't request action from action-response thread
	executeActionAsync("showGarrisonDialog", [this, up, down, questionID]()
	{
		// units of a reward or of a joining monster that do not fit into the army are offered by an army without owner
		const bool unitsWithoutOwner = up->tempOwner == PlayerColor::UNFLAGGABLE;
		const bool ownGarrison = up->tempOwner == down->tempOwner
			&& nullkiller->settings->isGarrisonTroopsUsageAllowed()
			&& !cc->getStartInfo()->restrictedGarrisonsForAI();

		if(!up->isLocked() && (unitsWithoutOwner || ownGarrison))
		{
			pickBestCreatures(down, up);
		}

		answerQuestion(questionID, 0);
	});
}

void AIGateway::showMapObjectSelectDialog(QuestionID questionID, const Component & icon, const MetaString & title, const MetaString & description, const std::vector<ObjectInstanceID> & objects)
{
	status.addQuestion(questionID, "Map object select question");
	executeActionAsync("showMapObjectSelectDialog", [this, questionID, objects]()
	{
		// selectedObject is only set by our own Town Portal cast; a dialog opened by a map object,
		// e.g. Toll Town Gate, is cancelled instead of answered with a town that was not offered
		if(vstd::contains(objects, selectedObject))
			answerQuestion(questionID, selectedObject.getNum());
		else
			cc->sendQuestionAnswer(std::nullopt, questionID);

		selectedObject = ObjectInstanceID();
	});
}

bool AIGateway::makePossibleUpgrades(const CArmedInstance * obj)
{
	if(!obj)
		return false;

	bool upgraded = false;

	for(int i = 0; i < GameConstants::ARMY_SIZE; i++)
	{
		if(const CStackInstance * s = obj->getStackPtr(SlotID(i)))
		{
			UpgradeInfo upgradeInfo(s->getId());
			do
			{
				cc->fillUpgradeInfo(obj, SlotID(i), upgradeInfo);

				if(upgradeInfo.hasUpgrades())
				{
					// creature at given slot might have alternative upgrades, pick best one
					CreatureID upgID = *vstd::maxElementByFun(upgradeInfo.getAvailableUpgrades(), [](const CreatureID & id)
						{
							return LIBRARY->creh->getCombatValue().getAIValue(id.toCreature());
						});

					auto oldValue = LIBRARY->creh->getCombatValue().getAIValue(s->getCreature());
					auto newValue = LIBRARY->creh->getCombatValue().getAIValue(upgID.toCreature());

					if(newValue > oldValue && nullkiller->getFreeResources().canAfford(upgradeInfo.getUpgradeCostsFor(upgID) * s->getCount()))
					{
						const CreatureID oldID = s->getId();
						cc->upgradeCreature(obj, SlotID(i), upgID);

						// rejected request leaves the stack as it was, so asking again would never end
						s = obj->getStackPtr(SlotID(i));
						if(!s || s->getId() == oldID)
						{
							logAi->error("Failed to upgrade %s in slot %d of %s", oldID.toCreature()->getNamePluralTranslated(), i, obj->getObjectNameTextID());
							break;
						}

						upgraded = true;
						logAi->debug("Upgraded %d %s to %s", s->getCount(), oldID.toCreature()->getNamePluralTranslated(),
							s->getCreature()->getNamePluralTranslated());
					}
					else
						break;
				}
			}
			while(upgradeInfo.hasUpgrades());
		}
	}

	return upgraded;
}

void AIGateway::makeTurn()
{
	try
	{
		auto day = cc->getCalendar().getCurrentDay();
		logAi->info("Player %d (%s) starting turn, day %d", playerID, playerID.toString(), day);

		std::shared_lock gsLock(CGameState::mutex);
		visitTownsWithHeroes(); // before planning, which depends on movement points and mana
		cheatMapReveal(nullkiller);
		memorizeVisitableObjs(nullkiller->memory, nullkiller->dangerHitMap, playerID, cc);
		memorizeRevisitableObjs(nullkiller->memory, playerID, cc);

		const auto start = std::chrono::high_resolution_clock::now();
		nullkiller->makeTurn();
		saveMemory();
		// paths are computed again next turn - meanwhile other AI players can use the buffers
		nullkiller->invalidatePaths();
		const auto timeElapsedMs = timeElapsed(start);
		if(timeElapsedMs > 5000)
			logAi->warn("PERFORMANCE: NK2 makeTurn took %ld ms", timeElapsedMs);
		else
			logAi->info("PERFORMANCE: NK2 makeTurn took %ld ms", timeElapsedMs);

		for (const auto *h : cc->getHeroesInfo())
		{
			if (h->movementPointsRemaining())
				logAi->warn("Hero %s has %d MP left", h->getNameTextID(), h->movementPointsRemaining());
		}

		endTurn();
	}
	catch (const InterruptionRequestedException &)
	{
		logAi->debug("Making turn thread has been interrupted. We'll end without calling endTurn.");
	}
	catch (const TerminationRequestedException &)
	{
		logAi->debug("Making turn thread has been terminated. We'll end without calling endTurn");
	}
}

void AIGateway::performObjectInteraction(const CGObjectInstance * obj, HeroPtr heroPtr)
{
	LOG_TRACE_PARAMS(logAi, "Hero %s and object %s at %s", heroPtr->getNameTextID() % obj->getObjectNameTextID() % obj->anchorPos().toString());
	switch(obj->ID)
	{
	case Obj::TOWN:
		if(heroPtr->getVisitedTown()) //we are inside, not just attacking
		{
			makePossibleUpgrades(heroPtr.get());

			std::unique_lock lockGuard(nullkiller->aiStateMutex);

			if(!heroPtr->getVisitedTown()->getGarrisonHero() || !nullkiller->isHeroLocked(heroPtr->getVisitedTown()->getGarrisonHero()))
				moveCreaturesToHero(heroPtr->getVisitedTown());

			if(nullkiller->heroManager->getHeroRoleOrDefault(heroPtr) == HeroRole::MAIN && !heroPtr->hasSpellbook()
				&& nullkiller->getFreeGold() >= GameConstants::SPELLBOOK_GOLD_COST)
			{
				if(heroPtr->getVisitedTown()->hasBuilt(BuildingID::MAGES_GUILD_1))
					cc->buyArtifact(heroPtr.get(), ArtifactID::SPELLBOOK);
			}
		}
		break;
	case Obj::HILL_FORT:
		makePossibleUpgrades(heroPtr.get());
		break;
	}
}

void AIGateway::moveCreaturesToHero(const CGTownInstance * t)
{
	// the garrison may be held by an allied hero
	if(t->getVisitingHero() && t->armedGarrison() && t->getVisitingHero()->tempOwner == t->getUpperArmy()->tempOwner)
	{
		pickBestCreatures(t->getVisitingHero(), t->getUpperArmy());
	}
}

void AIGateway::pickBestCreatures(const CArmedInstance * destinationArmy, const CArmedInstance * source)
{
	if(source->stacksCount() == 0)
		return;

	const CArmedInstance * armies[] = {destinationArmy, source};

	auto bestArmy = nullkiller->armyManager->getBestArmy(destinationArmy, destinationArmy, source, cc->getTile(source->visitablePos())->getTerrainID());

	for(auto army : armies)
	{
		// move first stack at first slot if empty to avoid can not take away last creature
		if(!army->hasStackAtSlot(SlotID(0)) && army->stacksCount() > 0)
		{
			cc->mergeOrSwapStacks(
				army,
				army,
				SlotID(0),
				army->Slots().begin()->first);
		}
	}

	//foreach best type -> iterate over slots in both armies and if it's the appropriate type, send it to the slot where it belongs
	for(SlotID i = SlotID(0); i.validSlot(); i.advance(1)) //i-th strongest creature type will go to i-th slot
	{
		if(i.getNum() >= bestArmy.size())
		{
			if(destinationArmy->hasStackAtSlot(i))
			{
				auto creature = destinationArmy->getCreature(i);
				auto targetSlot = source->getSlotFor(creature);

				if(targetSlot.validSlot())
				{
					// remove unwanted creatures
					cc->mergeOrSwapStacks(destinationArmy, source, i, targetSlot);
				}
				else if(destinationArmy->getStack(i).estimateCombatValue() < destinationArmy->estimateCombatValue() / 100)
				{
					// dismiss creatures if the amount is small
					cc->dismissCreature(destinationArmy, i);
				}
			}

			continue;
		}

		const CCreature * targetCreature = bestArmy[i.getNum()].creature;

		for(auto armyPtr : armies)
		{
			for(SlotID j = SlotID(0); j.validSlot(); j.advance(1))
			{
				if(armyPtr->getCreature(j) == targetCreature && (i != j || armyPtr != destinationArmy)) //it's a searched creature not in dst SLOT
				{
					//can't take away last creature without split. generate a new stack with 1 creature which is weak but fast
					if(armyPtr == source
						&& source->needsLastStack()
						&& source->stacksCount() == 1
						&& (!destinationArmy->hasStackAtSlot(i) || destinationArmy->getCreature(i) == targetCreature))
					{
						auto weakest = nullkiller->armyManager->getBestUnitForScout(bestArmy, cc->getTile(source->visitablePos())->getTerrainID());

						if(weakest->creature == targetCreature)
						{
							if(1 == source->getStackCount(j))
								break;

							// move all except 1 of weakest creature from source to destination
							cc->splitStack(
								source,
								destinationArmy,
								j,
								destinationArmy->getSlotFor(targetCreature),
								destinationArmy->getStackCount(i) + source->getStackCount(j) - 1);

							break;
						}
						else
						{
							// Source last stack is not weakest. Move 1 of weakest creature from destination to source
							cc->splitStack(
								destinationArmy,
								source,
								destinationArmy->getSlotFor(weakest->creature),
								source->getFreeSlot(),
								1);
						}
					}

					cc->mergeOrSwapStacks(armyPtr, destinationArmy, j, i);
				}
			}
		}
	}

	//TODO - having now strongest possible army, we may want to think about arranging stacks
}

void AIGateway::recruitCreatures(const CGDwelling * d, const CArmedInstance * recruiter)
{
	//now used only for visited dwellings / towns, not BuyArmy goal
	std::vector<int> levels(d->creatures.size());
	std::iota(levels.begin(), levels.end(), 0);

	// recruits replace the weakest stack of a full army, so the most valuable level goes first
	if(d->ID != Obj::TOWN)
	{
		std::ranges::stable_sort(levels, std::greater<>(), [&](int level) -> int64_t
		{
			const auto & [available, creatures] = d->creatures[level];
			if(creatures.empty())
				return 0;

			const auto * creature = creatures.back().toCreature();
			const int affordable = std::min<int>(available, cc->getResourceAmount().affordableCount(creature->getFullRecruitCost()));
			return LIBRARY->creh->getCombatValue().getAIValue(creature) * affordable;
		});
	}

	for(const int i : levels)
	{
		if(!d->creatures[i].second.size())
			continue;

		CreatureID creID = d->creatures[i].second.back();
		int count = std::min<int>(d->creatures[i].first, cc->getResourceAmount().affordableCount(creID.toCreature()->getFullRecruitCost()));
		if(count <= 0)
			continue;

		ArtifactID warMachine = creID.toCreature()->warMachine;

		if(warMachine.hasValue())
		{
			const auto * hero = dynamic_cast<const CGHeroInstance *>(recruiter);
			if(!hero || !hero->canRecruitWarMachine(warMachine))
				continue;

			vstd::amin(count, 1);
		}
		else if(!recruiter->getSlotFor(creID).validSlot())
		{
			for(const auto & stack : recruiter->Slots())
			{
				if(!stack.second->getType())
					continue;

				auto duplicatingSlot = recruiter->getSlotFor(stack.second->getCreature());

				if(duplicatingSlot != stack.first)
				{
					cc->mergeStacks(recruiter, recruiter, stack.first, duplicatingSlot);
					break;
				}
			}

			if(!recruiter->getSlotFor(creID).validSlot())
			{
				// in towns weak stacks stay available for transfer to other heroes
				if(d->ID == Obj::TOWN)
					continue;

				const SlotID replaced = nullkiller->armyManager->findStackToReplace(*recruiter, creID, count);
				if(!replaced.validSlot())
					continue;

				cc->dismissCreature(recruiter, replaced);
			}
		}

		cc->recruitCreatures(d, recruiter, creID, count, i);
	}
}

void AIGateway::battleStart(const BattleID & battleID, const CCreatureSet * army1, const CCreatureSet * army2, int3 tile, const CGHeroInstance * hero1, const CGHeroInstance * hero2, BattleSide side, bool replayAllowed)
{
	assert(!playerID.isValidPlayer() || status.getBattle() == UPCOMING_BATTLE);
	status.setBattle(ONGOING_BATTLE);
	// battle tile may be hidden, e.g. when teleporting via monolith into enemy hero on fog-covered exit
	const CGObjectInstance * presumedEnemy = cc->isVisible(tile) ? vstd::backOrNull(cc->getVisitableObjs(tile)) : nullptr;
	battlename = boost::str(boost::format("Starting battle of %s attacking %s at %s") % (hero1 ? hero1->getNameTextID() : "a army") % (presumedEnemy ? presumedEnemy->getObjectNameTextID() : "unknown enemy") % tile.toString());

	const auto * defender = dynamic_cast<const CArmedInstance *>(army2);
	if(defender && defender->ID == Obj::EVENT)
	{
		// map events are not visible to players, so their guards are known only after a battle
		nullkiller->memory->rememberHiddenGuard(tile, defender->estimateCombatValue());
	}
	else if(side == BattleSide::ATTACKER && hero1 && defender && !cc->isVisible(tile))
	{
		// enemy on a hidden tile is known only while the battle lasts
		const double defenderSkill = hero2 ? nullkiller->heroManager->getFightingStrengthCached(hero2) : 1;
		const auto defenderStrength = static_cast<uint64_t>(nullkiller->dangerEvaluator->evaluateDanger(defender) * defenderSkill);
		// estimate may be too low, but if this hero loses then an equal one would lose too
		nullkiller->memory->rememberHiddenGuard(tile, std::max(defenderStrength, getHeroFightingStrength(hero1, hero1)));
	}

	CAdventureAI::battleStart(battleID, army1, army2, tile, hero1, hero2, side, replayAllowed);
}

void AIGateway::battleEnd(const BattleID & battleID, const BattleResult * br, QuestionID questionID)
{
	assert(status.getBattle() == ONGOING_BATTLE);
	status.setBattle(ENDING_BATTLE);
	bool won = br->winner == cc->getBattle(battleID)->battleGetMySide();
	logAi->debug("Player %d (%s): I %s the %s!", playerID, playerID.toString(), (won ? "won" : "lost"), battlename);
	battlename.clear();

	if(won)
		nullkiller->memory->forgetHiddenGuard(cc->getBattle(battleID)->getBattle()->getLocation());

	CAdventureAI::battleEnd(battleID, br, questionID);

	// gosolo
	if(questionID != QuestionID::NONE && cc->getPlayerState(playerID)->isHuman())
	{
		status.addQuestion(questionID, "Confirm battle question");

		executeActionAsync("battleEnd", [this, questionID]()
		{
			answerQuestion(questionID, 0);
		});
	}
}

void AIGateway::waitTillFree()
{
	auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
	status.waitTillFree();
}

std::vector<const CGObjectInstance *> AIGateway::getFlaggedObjects() const
{
	std::vector<const CGObjectInstance *> ret;
	for(const ObjectInstanceID objId : nullkiller->memory->visitableObjs)
	{
		const CGObjectInstance * obj = cc->getObjInstance(objId);
		if(obj && obj->tempOwner == playerID)
			ret.push_back(obj);
	}
	return ret;
}

void AIGateway::visitTownsWithHeroes()
{
	for(const auto * town : cc->getTownsInfo())
	{
		cc->visitTown(town);
		waitTillFree(); // visit may cause level-up or commander resurrection offer
	}
}

HeroMovementResult AIGateway::moveHeroToTile(const int3 dst, const HeroPtr & heroPtr)
{
	// a reply sent earlier, e.g. to a level-up, may open another question on the server,
	// which would reject the movement
	waitTillFree();

	if(!heroPtr.isVerified())
		throw cannotFulfillGoalException("Hero was lost!");

	if(heroPtr->isGarrisoned() && heroPtr->getVisitedTown())
	{
		if(!nullkiller->canSwapGarrisonHero(heroPtr->getVisitedTown()))
			throw cannotFulfillGoalException("Hero can not leave garrison, wandering heroes limit is reached!");

		cc->swapGarrisonHero(heroPtr->getVisitedTown());
		moveCreaturesToHero(heroPtr->getVisitedTown());
	}

	//TODO: consider if blockVisit objects change something in our checks: AIUtility::isBlockVisitObj()

	auto afterMovementCheck = [&]() -> void
	{
		waitTillFree(); //movement may cause battle or blocking dialog
		if(!heroPtr.isVerified())
		{
			lostHero(heroPtr);
			teleportChannelProbingList.clear();
			if(status.channelProbing()) // if hero lost during channel probing we need to switch this mode off
				status.setChannelProbing(false);
			throw cannotFulfillGoalException("Hero was lost!");
		}
	};

	auto throwOnFailedMovement = [&]() -> void
	{
		auto movementResult = status.getLastMovementResult(heroPtr->id);
		if(movementResult && movementResult->result == TryMoveHero::FAILED)
		{
			logAi->warn(
				"Movement request for hero %s from %s to %s failed.",
				heroPtr->getNameTextID(),
				movementResult->start.toString(),
				movementResult->end.toString());
			throw cannotFulfillGoalException("Hero movement request failed.");
		}
	};

	logAi->debug("Moving hero %s to tile %s", heroPtr->getNameTextID(), dst.toString());
	int3 startHpos = heroPtr->visitablePos();
	bool ret = false;
	if(startHpos == dst)
	{
		//FIXME: this assertion fails also if AI moves onto defeated guarded object
		//assert(cb->getVisitableObjs(dst).size() > 1); //there's no point in revisiting tile where there is no visitable object
		status.clearLastMovementResult(heroPtr->id);
		cc->moveHero(*heroPtr, heroPtr->convertFromVisitablePos(dst), false);
		afterMovementCheck(); // TODO: is it feasible to hero get killed there if game work properly?
		throwOnFailedMovement();
		// If revisiting, teleport probing is never done, and so the entries into the list would remain unused and uncleared
		teleportChannelProbingList.clear();
		// not sure if AI can currently reconsider to attack bank while staying on it. Check issue 2084 on mantis for more information.
		ret = true;
	}
	else
	{
		CGPath path;
		nullkiller->getPathsInfo(heroPtr.get())->getPath(path, dst);
		if(path.nodes.empty())
		{
			logAi->debug("Hero %s has no current path to %s.", heroPtr->getNameTextID(), dst.toString());
			return HeroMovementResult::BLOCKED;
		}
		int i = (int)path.nodes.size() - 1;

		auto getObj = [&](int3 coord, bool ignoreHero)
		{
			auto tile = cc->tryGetTile(coord);
			assert(tile);
			return cc->tryGetObj(tile->topVisitableObj(ignoreHero));
		};

		auto isTeleportAction = [&](EPathNodeAction action) -> bool
		{
			if(action != EPathNodeAction::TELEPORT_NORMAL && action != EPathNodeAction::TELEPORT_BLOCKING_VISIT)
			{
				if(action != EPathNodeAction::TELEPORT_BATTLE)
				{
					return false;
				}
			}

			return true;
		};

		auto getDestTeleportObj = [&](const CGObjectInstance * currentObject, const CGObjectInstance * nextObjectTop, const CGObjectInstance * nextObject) -> const CGObjectInstance *
		{
			if(CGTeleport::isConnected(currentObject, nextObjectTop))
				return nextObjectTop;
			if(nextObjectTop && nextObjectTop->ID == Obj::HERO)
			{
				if(CGTeleport::isConnected(currentObject, nextObject))
					return nextObject;
			}

			return nullptr;
		};

		auto doMovement = [&](int3 dst, bool transit, const EPathfindingLayer & layer)
		{
			// Mirror server-side check: interaction with objects of players that were not met yet
			// is not allowed while simultaneous turns are active. Abort instead of sending doomed request
			if(const TerrainTile * tile = cc->tryGetTile(heroPtr->convertFromVisitablePos(dst)))
			{
				for(const auto & objectID : tile->visitableObjects)
				{
					const CGObjectInstance * obj = cc->getObjInstance(objectID);
					if(obj && !canInteractWithObject(nullkiller.get(), obj))
						throw cannotFulfillGoalException("Objects of players that we have not met yet can not be visited during simultaneous turns!");
				}
			}

			status.clearLastMovementResult(heroPtr->id);
			cc->moveHero(*heroPtr, heroPtr->convertFromVisitablePos(dst), transit, layer);
		};

		// hero may land on another exit than requested, e.g. when the requested tile got occupied
		auto markLandingTeleportVisited = [&]()
		{
			if(const auto * landing = getObj(heroPtr->visitablePos(), true); CGTeleport::isTeleport(landing))
				nullkiller->memory->markObjectVisited(landing);
		};

		// uses the teleport under the hero, or the one he steps onto
		auto doTeleportMovement = [&](ObjectInstanceID exitId, int3 exitPos, const CGPathNode * entryNode = nullptr)
		{
			if(cc->tryGetObj(exitId) && cc->tryGetObj(exitId)->ID == Obj::WHIRLPOOL)
			{
				nullkiller->armyFormation->rearrangeArmyForWhirlpool(*heroPtr);
			}

			destinationTeleport = exitId;
			if(exitPos.isValid())
				destinationTeleportPos = exitPos;
			if(entryNode)
				doMovement(entryNode->coord, false, entryNode->layer);
			else
			{
				status.clearLastMovementResult(heroPtr->id);
				cc->moveHero(*heroPtr, heroPtr->pos, false);
			}
			destinationTeleport = ObjectInstanceID();
			destinationTeleportPos = int3(-1);
			afterMovementCheck();
			throwOnFailedMovement();
		};

		auto doChannelProbing = [&]() -> void
		{
			auto currentPos = heroPtr->visitablePos();
			auto currentTeleport = getObj(currentPos, true);

			if(currentTeleport)
			{
				auto currentExit = currentTeleport->id;

				status.setChannelProbing(true);
				for(auto exit : teleportChannelProbingList)
					doTeleportMovement(exit, int3(-1));

				teleportChannelProbingList.clear();
				status.setChannelProbing(false);

				doTeleportMovement(currentExit, currentPos);
			}
			else
			{
				logAi->debug("Unexpected channel probbing at " + currentPos.toString());

				teleportChannelProbingList.clear();
				status.setChannelProbing(false);
			}
		};

		teleportChannelProbingList.clear();
		status.setChannelProbing(false);

		for(; i > 0; i--)
		{
			int3 currentCoord = path.nodes[i].coord;
			const auto & nextNode = path.nodes[i - 1];
			int3 nextCoord = nextNode.coord;

			if(currentCoord != heroPtr->visitablePos())
			{
				// hero without whirlpool protection leaves through a random exit
				if(findObjectOfType(cc->getVisitableObjs(heroPtr->visitablePos()), Obj::WHIRLPOOL))
					throw stalePlanException("Whirlpool sent hero to another exit.");

				logAi->warn(
					"Stopping stale movement path for hero %s: expected current tile %s, actual tile is %s.",
					heroPtr->getNameTextID(),
					currentCoord.toString(),
					heroPtr->visitablePos().toString());
				throw cannotFulfillGoalException("Hero movement path diverged.");
			}

			auto currentObject = getObj(currentCoord, true);
			auto nextObjectTop = getObj(nextCoord, false);
			auto nextObject = getObj(nextCoord, true);
			const auto * castleGateTown = dynamic_cast<const CGTownInstance *>(nextObjectTop);
			if(isTeleportAction(nextNode.action) && castleGateTown && dynamic_cast<const CGTownInstance *>(currentObject))
			{
				status.clearLastMovementResult(heroPtr->id);
				cc->teleportHero(heroPtr.get(), castleGateTown);
				afterMovementCheck();
				throwOnFailedMovement();
				continue;
			}

			auto destTeleportObj = getDestTeleportObj(currentObject, nextObjectTop, nextObject);
			if(isTeleportAction(nextNode.action) && destTeleportObj != nullptr)
			{
				//we use special login if hero standing on teleporter it's mean we need
				doTeleportMovement(destTeleportObj->id, nextCoord);
				if(teleportChannelProbingList.size())
					doChannelProbing();
				markLandingTeleportVisited();

				continue;
			}

			//stop sending move requests if the next node can't be reached at the current turn (hero exhausted his move points)
			if(nextNode.turns)
			{
				//blockedHeroes.insert(h); //to avoid attempts of moving heroes with very little MPs
				return startHpos == heroPtr->visitablePos()
					? HeroMovementResult::BLOCKED
					: HeroMovementResult::PROGRESSED;
			}

			// a hidden map event on the way may take movement points or give non-native units,
			// so the planned step may cost more than the hero has
			const int movementPoints = heroPtr->movementPointsRemaining();
			const int stepCost = CPathfinderHelper(*cc, heroPtr.get(), PathfinderOptions(*cc))
				.getMovementCost(currentCoord, nextCoord, nextNode.layer, movementPoints);

			if(movementPoints <= 0 || movementPoints < stepCost)
			{
				logAi->debug(
					"Stopping movement path for hero %s before moving to %s: has %d movement points, step costs %d.",
					heroPtr->getNameTextID(),
					nextCoord.toString(),
					movementPoints,
					stepCost);
				return startHpos == heroPtr->visitablePos()
					? HeroMovementResult::BLOCKED
					: HeroMovementResult::PROGRESSED;
			}

			// entering a whirlpool teleports the hero at once, so its exit is chosen before the step
			if(dynamic_cast<const CGWhirlpool *>(nextObjectTop) && i >= 2 && isTeleportAction(path.nodes[i - 2].action))
			{
				const auto & exitNode = path.nodes[i - 2];
				const auto * exitObject = getDestTeleportObj(nextObjectTop, getObj(exitNode.coord, false), getObj(exitNode.coord, true));

				if(exitObject)
				{
					doTeleportMovement(exitObject->id, exitNode.coord, &nextNode);
					markLandingTeleportVisited();

					i--; // hero is already at the whirlpool exit
					continue;
				}
			}

			bool isConnected = false;
			bool isNextObjectTeleport = false;
			// Check there is node after next one; otherwise transit is pointless
			if(i - 2 >= 0)
			{
				isConnected = CGTeleport::isConnected(nextObjectTop, getObj(path.nodes[i - 2].coord, false));
				isNextObjectTeleport = CGTeleport::isTeleport(nextObjectTop) && !dynamic_cast<const CGWhirlpool *>(nextObjectTop);
			}
			// Hero should be able to go through object if it's allow transit
			const bool transit = isConnected || isNextObjectTeleport || nextNode.layer == EPathfindingLayer::AIR;
			doMovement(nextCoord, transit, nextNode.layer);

			afterMovementCheck();
			throwOnFailedMovement();

			// guards of a map event may have been defeated by another player, then there is no battle
			if(!transit && heroPtr->visitablePos() == nextCoord)
				nullkiller->memory->forgetHiddenGuard(nextCoord);

			auto movementResult = status.getLastMovementResult(heroPtr->id);
			if(movementResult && movementResult->result == TryMoveHero::BLOCKING_VISIT)
			{
				i--;
				break;
			}

			if(teleportChannelProbingList.size())
				doChannelProbing();

			// a visit on the way, e.g. a map event, may stop the hero or take his movement points
			if(i > 1 && (heroPtr->visitablePos() != nextCoord || !heroPtr->movementPointsRemaining()))
				break;
		}

		if(path.nodes[0].action == EPathNodeAction::BLOCKING_VISIT || path.nodes[0].action == EPathNodeAction::BATTLE)
		{
			// when we take resource we do not reach its position. We even might not move
			// also guarded town is not get visited automatically after capturing
			ret = heroPtr.isVerified() && i == 0;
		}
	}
	if(heroPtr.isVerified())
	{
		if(auto visitedObject = vstd::frontOrNull(cc->getVisitableObjs(heroPtr->visitablePos()))) //we stand on something interesting
		{
			if(visitedObject != *heroPtr)
			{
				performObjectInteraction(visitedObject, heroPtr);
				ret = true;
			}
		}
	}
	if(heroPtr.isVerified()) //we could have lost hero after last move
	{
		// a hero sent onto a one-way entrance who is still on it could not use it, because all its exits are blocked
		const auto * entrance = dst == heroPtr->visitablePos()
			? findObjectOfType(cc->getVisitableObjs(dst), Obj::MONOLITH_ONE_WAY_ENTRANCE)
			: nullptr;

		if(entrance)
		{
			logAi->debug("All exits of one-way portal %d are blocked, it will not be used until the end of turn", entrance->id.getNum());
			nullkiller->memory->markOneWayPortalBlocked(entrance->id, cc->getCalendar().getCurrentDay());
		}

		ret = ret || (dst == heroPtr->visitablePos());

		logAi->debug("Hero %s moved from %s to %s. Returning %d.", heroPtr->getNameTextID(), startHpos.toString(), heroPtr->visitablePos().toString(), ret);
	}

	if(ret)
		return HeroMovementResult::COMPLETE;
	if(heroPtr.isVerified() && startHpos != heroPtr->visitablePos())
		return HeroMovementResult::PROGRESSED;
	return HeroMovementResult::BLOCKED;
}

void AIGateway::buildStructure(const CGTownInstance * t, BuildingID building)
{
	auto name = t->getTown()->buildings.at(building)->getNameTranslated();
	logAi->debug("Player %d will build %s in town of %s at %s", playerID, name, t->getNameTextID(), t->anchorPos().toString());
	cc->buildBuilding(t, building); //just do this;
}

void AIGateway::tryRealize(Goals::DigAtTile & g)
{
	assert(g.hero->visitablePos() == g.tile); //surely we want to crash here?
	if(g.hero->diggingStatus() == EDiggingStatus::CAN_DIG)
	{
		cc->dig(g.hero);
	}
	else
	{
		throw cannotFulfillGoalException("A hero can't dig!\n");
	}
}

void AIGateway::tryRealize(Goals::Trade & g) //trade
{
	if(cc->getResourceAmount(GameResID(g.resID)) >= g.value) //goal is already fulfilled. Why we need this check, anyway?
		throw goalFulfilledException(sptr(g));

	int acquiredResources = 0;
	if(const CGObjectInstance * obj = cc->tryGetObj(ObjectInstanceID(g.objid)))
	{
		if(const auto * m = dynamic_cast<const IMarket*>(obj))
		{
			auto freeRes = cc->getResourceAmount(); //trade only resources which are not reserved
			for(const auto & [res, amount] : freeRes.nonZeroEntries())
			{
				if(res.getNum() == g.resID) //sell any other resource
					continue;

				int toGive;
				int toGet;
				m->getOffer(res.getNum(), g.resID, toGive, toGet, EMarketMode::RESOURCE_RESOURCE);
				toGive = static_cast<int>(toGive * (amount / toGive)); //round down
				//TODO trade only as much as needed
				if (toGive) //don't try to sell 0 resources
				{
					cc->trade(m->getObjInstanceID(), EMarketMode::RESOURCE_RESOURCE, res, GameResID(g.resID), toGive);
					acquiredResources = static_cast<int>(toGet * (amount / toGive));
					logAi->debug("Traded %d of %s for %d of %s at %s", toGive, res, acquiredResources, g.resID, obj->getObjectNameTextID());
				}
				if (cc->getResourceAmount(GameResID(g.resID)))
					throw goalFulfilledException(sptr(g)); //we traded all we needed
			}

			throw cannotFulfillGoalException("I cannot get needed resources by trade!");
		}
		else
		{
			throw cannotFulfillGoalException("I don't know how to use this object to raise resources!");
		}
	}
	else
	{
		throw cannotFulfillGoalException("No object that could be used to raise resources!");
	}
}

void AIGateway::endTurn()
{
	logAi->info("Player %d (%s) ends turn", playerID, playerID.toString());
	if(!status.haveTurn())
	{
		logAi->error("Not having turn at the end of turn???");
	}

	logAi->debug("Resources at the end of turn: %s", cc->getResourceAmount().toString());

	// a battle that took the last hero may still be finishing, and the defeat is reported only after it
	waitTillFree();

	if(cc->getPlayerStatus(playerID) != EPlayerStatus::INGAME)
	{
		logAi->info("Ending turn is not needed because we already lost");
		return;
	}

	// retry only a rejected request, e.g. while a dialog is still open. The turn can not tell whether the request
	// was rejected: our next turn may start before the server answers
	do
	{
		lastEndTurnRejected = false;
		cc->endTurn();
	}
	while(lastEndTurnRejected);

	logGlobal->info("Player %d (%s) ended turn", playerID, playerID.toString());
}

void AIGateway::buildArmyIn(const CGTownInstance * t)
{
	makePossibleUpgrades(t->getVisitingHero());
	makePossibleUpgrades(t);
	recruitCreatures(t, t->getUpperArmy());
	moveCreaturesToHero(t);
}

void AIGateway::finish()
{
	nullkiller->makingTurnInterruption.interruptThread();

	if (asyncTasks)
	{
		asyncTasks->wait();
		asyncTasks.reset();
	}
}

void AIGateway::executeActionAsync(const std::string & description, const std::function<void()> & whatToDo)
{
	if (!asyncTasks)
		throw std::runtime_error("Attempt to execute task on shut down AI state!");

	asyncTasks->run([description, whatToDo]() noexcept
	{
		ScopedThreadName guard("NK2AI::AIGateway::" + description);
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			whatToDo();
		}
		catch (const TerminationRequestedException &)
		{
			logAi->debug("%s thread has been terminated. We'll end it immediately", description);
		}
	});
}

void AIGateway::lostHero(const HeroPtr & heroPtr) const
{
	logAi->debug("I lost my hero %s. It's best to forget and move on.", heroPtr.nameOrDefault());
	nullkiller->invalidatePathfinderData();
}

void AIGateway::answerQuestion(const QuestionID questionID, const int selection) const
{
	logAi->debug("I'll answer the question %d giving the choice %d", questionID, selection);
	if(questionID != QuestionID(-1))
	{
		cc->selectionMade(selection, questionID);
	}
	else
	{
		logAi->debug("Since the question ID is %d, the answer won't be sent. This is not a real question!", questionID);
		//do nothing
	}
}

void AIGateway::requestSent(const CPackForServer * pack, int requestID)
{
	if(auto reply = dynamic_cast<const QuestionAnswer *>(pack))
	{
		status.attemptedAnsweringQuestion(reply->questionID, requestID);
		return;
	}

	// the server names a rejected request by this id
	logAi->debug("Sent request %s with id %d", typeid(*pack).name(), requestID);
	++sentRequestsCount;
}

std::string AIGateway::getBattleAIName() const
{
	if(settings["ai"]["combatEnemyAI"].getType() == JsonNode::JsonType::DATA_STRING)
		return settings["ai"]["combatEnemyAI"].String();
	else
		return "BattleAI";
}

void AIGateway::validateObject(const CGObjectInstance * obj)
{
	validateObject(ObjectIdRef(obj->id, cc.get()));
}

void AIGateway::validateObject(ObjectIdRef obj)
{
	if(!obj)
	{
		nullkiller->memory->removeFromMemory(obj);
	}
}

AIStatus::AIStatus(AIGateway * aiGw)
	: aiGw(aiGw)
{
	battle = NO_BATTLE;
	havingTurn = false;
	ongoingHeroMovement = false;
	ongoingChannelProbing = false;
}

AIStatus::~AIStatus()
{

}

void AIStatus::setBattle(BattleState BS)
{
	std::unique_lock<std::mutex> lock(mx);
	LOG_TRACE_PARAMS(logAi, "battle state=%d", (int)BS);
	battle = BS;
	cv.notify_all();
}

BattleState AIStatus::getBattle()
{
	std::unique_lock<std::mutex> lock(mx);
	return battle;
}

void AIStatus::addQuestion(QuestionID ID, std::string description)
{
	if(ID == QuestionID(-1))
	{
		logAi->debug("The \"question\" has an id %d, it'll be ignored as non-question. Description: %s", ID, description);
		return;
	}

	assert(ID.getNum() >= 0);
	std::unique_lock<std::mutex> lock(mx);

	assert(!vstd::contains(remainingQuestions, ID));

	remainingQuestions[ID] = description;

	cv.notify_all();
	logAi->debug("Adding question %d - %s. Total questions count: %d", ID, description, remainingQuestions.size());
}

void AIStatus::removeQuestion(QuestionID ID)
{
	assert(vstd::contains(remainingQuestions, ID));

	std::string description = remainingQuestions[ID];
	remainingQuestions.erase(ID);

	cv.notify_all();
	logAi->debug("Removing question %d - %s. Total questions count: %d", ID, description, remainingQuestions.size());
}

int AIStatus::getQuestionsCount()
{
	std::unique_lock<std::mutex> lock(mx);
	return static_cast<int>(remainingQuestions.size());
}

void AIStatus::startedTurn()
{
	std::unique_lock<std::mutex> lock(mx);
	havingTurn = true;
	cv.notify_all();
}

void AIStatus::madeTurn()
{
	std::unique_lock<std::mutex> lock(mx);
	havingTurn = false;
	cv.notify_all();
}

void AIStatus::waitTillFree()
{
	std::unique_lock<std::mutex> lock(mx);
	while(battle != NO_BATTLE || !remainingQuestions.empty() || !objectsBeingVisited.empty() || ongoingHeroMovement)
	{
		cv.wait_for(lock, std::chrono::milliseconds(10));
		aiGw->nullkiller->makingTurnInterruption.interruptionPoint();
	}
}

bool AIStatus::haveTurn()
{
	std::unique_lock<std::mutex> lock(mx);
	return havingTurn;
}

void AIStatus::attemptedAnsweringQuestion(QuestionID questionID, int answerRequestID)
{
	std::unique_lock<std::mutex> lock(mx);
	assert(vstd::contains(remainingQuestions, questionID));
	std::string description = remainingQuestions[questionID];
	logAi->debug("Attempted answering question %d - %s. Request id=%d. Waiting for results...", questionID, description, answerRequestID);
	requestToQuestionID[answerRequestID] = questionID;
}

void AIStatus::receivedAnswerConfirmation(int answerRequestID, int result)
{
	std::unique_lock<std::mutex> lock(mx);
	assert(vstd::contains(requestToQuestionID, answerRequestID));
	QuestionID question = requestToQuestionID[answerRequestID];
	assert(vstd::contains(remainingQuestions, question));
	requestToQuestionID.erase(answerRequestID);

	if(result)
	{
		removeQuestion(question);
	}
	else
	{
		logAi->error("Something went really wrong, failed to answer question %d : %s", question.getNum(), remainingQuestions[question]);
		//TODO safely retry
	}
}

void AIStatus::heroVisit(const CGObjectInstance * obj, bool started)
{
	std::unique_lock<std::mutex> lock(mx);
	if(started)
	{
		objectsBeingVisited.push_back(obj ? obj->id : ObjectInstanceID::NONE);
	}
	else
	{
		// There can be more than one object visited at the time (eg. hero visits Subterranean Gate
		// causing visit to hero on the other side.
		// However, we are guaranteed that start/end visit notification maintain stack order.
		assert(!objectsBeingVisited.empty());
		objectsBeingVisited.pop_back();
	}
	cv.notify_all();
}

ObjectInstanceID AIStatus::getCurrentVisitedObject()
{
	std::unique_lock<std::mutex> lock(mx);
	return objectsBeingVisited.empty() ? ObjectInstanceID::NONE : objectsBeingVisited.back();
}

void AIStatus::clearLastMovementResult(ObjectInstanceID heroID)
{
	std::unique_lock<std::mutex> lock(mx);
	lastMovementResults.erase(heroID);
}

void AIStatus::recordMovementResult(const TryMoveHero & details)
{
	std::unique_lock<std::mutex> lock(mx);
	lastMovementResults[details.id] = details;
	cv.notify_all();
}

std::optional<TryMoveHero> AIStatus::getLastMovementResult(ObjectInstanceID heroID)
{
	std::unique_lock<std::mutex> lock(mx);
	auto result = lastMovementResults.find(heroID);
	if(result == lastMovementResults.end())
		return std::nullopt;

	return result->second;
}

void AIStatus::setMove(bool ongoing)
{
	std::unique_lock<std::mutex> lock(mx);
	ongoingHeroMovement = ongoing;
	cv.notify_all();
}

void AIStatus::setChannelProbing(bool ongoing)
{
	std::unique_lock<std::mutex> lock(mx);
	ongoingChannelProbing = ongoing;
	cv.notify_all();
}

bool AIStatus::channelProbing()
{
	return ongoingChannelProbing;
}

void AIGateway::invalidatePaths()
{
	nullkiller->invalidatePaths();
}

std::string AIGateway::heroRoleDebugText(const CGHeroInstance * hero) const
{
	// Reuse GatherArmyBehavior's baseline: 500 minimum strength and 10% of the receiving army.
	static constexpr uint64_t MIN_REINFORCEMENT_ARMY_STRENGTH = 500;
	static constexpr uint64_t REINFORCEMENT_ARMY_STRENGTH_DIVISOR = 10;
	std::unique_lock lockGuard(nullkiller->aiStateMutex, std::try_to_lock);
	if(!lockGuard.owns_lock())
		return {};

	const auto role = nullkiller->heroManager->getHeroRoleOrDefaultInefficient(hero);
	const auto armyStrength = hero->estimateCombatValue();
	uint64_t mainArmyStrength = armyStrength;
	bool isMainArmy = true;
	for(const auto * otherHero : cc->getHeroesInfo())
	{
		if(otherHero == hero)
			continue;

		const auto otherArmyStrength = otherHero->estimateCombatValue();
		mainArmyStrength = std::max(mainArmyStrength, otherArmyStrength);
		if(otherArmyStrength > armyStrength
			|| (otherArmyStrength == armyStrength && otherHero->id.getNum() < hero->id.getNum()))
			isMainArmy = false;
	}
	const auto reinforcementArmyStrength = std::max(
		MIN_REINFORCEMENT_ARMY_STRENGTH,
		mainArmyStrength / REINFORCEMENT_ARMY_STRENGTH_DIVISOR);

	if(role == HeroRole::MAIN && isMainArmy)
		return "MAIN/ARMY";
	if(role == HeroRole::SCOUT && isMainArmy)
		return "SCOUT/ARMY";
	if(role == HeroRole::SCOUT && armyStrength > reinforcementArmyStrength)
		return "SCOUT/REINF";
	if(role == HeroRole::MAIN)
		return "MAIN";
	if(isMainArmy)
		return "ARMY";
	return "SCOUT";
}

/*
 * ////////////////////////////////////
 * ////////// STATIC Methods //////////
 * ////////////////////////////////////
 */

void AIGateway::cheatMapReveal(const std::unique_ptr<Nullkiller> & nullkiller)
{
	if(nullkiller->cc->getCalendar().getCurrentDay() == 1) // No need to execute every day, only the first time
	{
		if(nullkiller->isOpenMap())
		{
			nullkiller->cc->sendMessage("vcmieagles");
		}
	}
}

void AIGateway::memorizeVisitableObjs(const std::unique_ptr<AIMemory> & memory,
                                      const std::unique_ptr<DangerHitMapAnalyzer> & dangerHitMap,
                                      const PlayerColor & playerID,
                                      const std::shared_ptr<CCallback> & cc)
{
	foreach_visible_tile_pos(*cc, [&](const int3 & pos)
	{
		// TODO: Inspect what not visible means when using verbose true
		for(const CGObjectInstance * obj : cc->getVisitableObjs(pos))
		{
			memorizeVisitableObj(obj, memory, dangerHitMap, playerID, cc);
		}
	});
}

void AIGateway::memorizeVisitableObj(const CGObjectInstance * obj,
                                     const std::unique_ptr<AIMemory> & memory,
                                     const std::unique_ptr<DangerHitMapAnalyzer> & dangerHitMap,
                                     const PlayerColor & playerID,
                                     const std::shared_ptr<CCallback> & cc)
{
	if(obj->ID == Obj::EVENT)
		return;

	memory->addVisitableObject(obj);

	if(obj->ID == Obj::HERO && cc->getPlayerRelations(obj->tempOwner, playerID) == PlayerRelations::ENEMIES)
	{
		dangerHitMap->resetHitmap();
	}
}

void AIGateway::memorizeRevisitableObjs(const std::unique_ptr<AIMemory> & memory, const PlayerColor & playerID, const std::shared_ptr<CCallback> & cc)
{
	if(cc->getCalendar().getDayOfWeek() == 1)
	{
		for(const ObjectInstanceID objId : memory->visitableObjs)
		{
			const CGObjectInstance * obj = cc->getObjInstance(objId);
			if(obj && isWeeklyRevisitable(playerID, obj))
				memory->markObjectUnvisited(obj);
		}
	}
}

void AIGateway::pickBestArtifacts(const std::shared_ptr<CCallback> & cc, const CGHeroInstance * h, const CGHeroInstance * other)
{
	auto equipBest = [cc](const CGHeroInstance * h, const CGHeroInstance * otherh, bool giveStuffToFirstHero) -> void
	{
		bool changeMade = false;
		std::set<std::pair<ArtifactInstanceID, ArtifactInstanceID>> swappedSet;
		do
		{
			changeMade = false;

			//we collect gear always in same order
			std::vector<ArtifactLocation> allArtifacts;
			if(giveStuffToFirstHero)
			{
				for(auto p : h->artifactsWorn)
				{
					if(p.second.getArt())
						allArtifacts.push_back(ArtifactLocation(h->id, p.first));
				}
			}
			for(auto slot : h->artifactsInBackpack)
				allArtifacts.push_back(ArtifactLocation(h->id, h->getArtPos(slot.getArt())));

			if(otherh)
			{
				for(auto p : otherh->artifactsWorn)
				{
					if(p.second.getArt())
						allArtifacts.push_back(ArtifactLocation(otherh->id, p.first));
				}
				for(auto slot : otherh->artifactsInBackpack)
					allArtifacts.push_back(ArtifactLocation(otherh->id, otherh->getArtPos(slot.getArt())));
			}
			//we give stuff to one hero or another, depending on giveStuffToFirstHero

			const CGHeroInstance * target = nullptr;
			if(giveStuffToFirstHero || !otherh)
				target = h;
			else
				target = otherh;

			for(auto location : allArtifacts)
			{
				if(location.artHolder == target->id && ArtifactUtils::isSlotEquipment(location.slot))
					continue; //don't reequip artifact we already wear

				if(location.slot == ArtifactPosition::MACH4) // don't attempt to move catapult
					continue;

				auto artHolder = cc->getHero(location.artHolder);
				auto s = artHolder->getSlot(location.slot);
				if(!s || s->locked) //we can't move locks
					continue;
				auto artifact = s->getArt();
				if(!artifact)
					continue;
				//FIXME: why are the above possible to be null?

				bool emptySlotFound = false;
				for(auto slot : artifact->getType()->getPossibleSlots().at(target->bearerType()))
				{
					if(target->isPositionFree(slot) && artifact->canBePutAt(target, slot, true)) //combined artifacts are not always allowed to move
					{
						ArtifactLocation destLocation(target->id, slot);
						cc->swapArtifacts(location, destLocation); //just put into empty slot
						emptySlotFound = true;
						changeMade = true;
						break;
					}
				}
				if(!emptySlotFound) //try to put that atifact in already occupied slot
				{
					int64_t artifactScore = getArtifactScoreForHero(target, artifact);

					for(auto slot : artifact->getType()->getPossibleSlots().at(target->bearerType()))
					{
						auto otherSlot = target->getSlot(slot);
						if(otherSlot && otherSlot->getArt()) //we need to exchange artifact for better one
						{
							int64_t otherArtifactScore = getArtifactScoreForHero(target, otherSlot->getArt());
							logAi->trace(
								"Comparing artifacts of %s: %s vs %s. Score: %d vs %d",
								target->getHeroTypeName(),
								artifact->getType()->getJsonKey(),
								otherSlot->getArt()->getType()->getJsonKey(),
								artifactScore,
								otherArtifactScore
							);

							//if that artifact is better than what we have, pick it
							//combined artifacts are not always allowed to move
							if(artifactScore > otherArtifactScore && artifact->canBePutAt(target, slot, true))
							{
								std::pair swapPair = std::minmax<ArtifactInstanceID>({artifact->getId(), otherSlot->artifactID});
								if(swappedSet.find(swapPair) != swappedSet.end())
								{
									logAi->warn(
										"Artifacts % s < -> % s have already swapped before, ignored.",
										artifact->getType()->getJsonKey(),
										otherSlot->getArt()->getType()->getJsonKey()
									);
									continue;
								}
								logAi->trace("Exchange artifacts %s <-> %s", artifact->getType()->getJsonKey(), otherSlot->getArt()->getType()->getJsonKey());

								if(!otherSlot->getArt()->canBePutAt(artHolder, location.slot, true))
								{
									ArtifactLocation destLocation(target->id, slot);
									ArtifactLocation backpack(artHolder->id, ArtifactPosition::BACKPACK_START);

									cc->swapArtifacts(destLocation, backpack);
									cc->swapArtifacts(location, destLocation);
								}
								else
								{
									cc->swapArtifacts(location, ArtifactLocation(target->id, target->getArtPos(otherSlot->getArt())));
								}

								changeMade = true;
								swappedSet.insert(swapPair);
								break;
							}
						}
					}
				}
				if(changeMade)
					break; //start evaluating artifacts from scratch
			}
		} while(changeMade);
	};

	equipBest(h, other, true);

	if(other)
		equipBest(h, other, false);
}

}
