/*
 * NetPacksClient.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ClientNetPackVisitors.h"

#include "Client.h"
#include "CPlayerInterface.h"
#include "windows/GUIClasses.h"
#include "windows/CCastleInterface.h"
#include "mapView/mapHandler.h"
#include "mainmenu/CMainMenu.h"
#include "adventureMap/AdventureMapInterface.h"
#include "adventureMap/CInGameConsole.h"
#include "battle/BattleInterface.h"
#include "battle/BattleLabResultWindow.h"
#include "battle/BattleWindow.h"
#include "GameEngine.h"
#include "GameInstance.h"
#include "gui/WindowHandler.h"
#include "render/IScreenHandler.h"
#include "widgets/MiscWidgets.h"
#include "CMT.h"
#include "GameChatHandler.h"
#include "CServerHandler.h"
#include "UIHelper.h"

#include "../lib/callback/CCallback.h"
#include "../lib/filesystem/Filesystem.h"
#include "../lib/filesystem/FileInfo.h"
#include "../lib/texts/CGeneralTextHandler.h"
#include "../lib/GameLibrary.h"
#include "../lib/mapping/CMap.h"
#include "../lib/VCMIDirs.h"
#include "../lib/CSoundBase.h"
#include "../lib/StartInfo.h"
#include "../lib/CConfigHandler.h"
#include "../lib/mapObjects/MiscObjects.h"
#include "../lib/mapObjects/CGMarket.h"
#include "../lib/mapObjects/CGTownInstance.h"
#include "../lib/gameState/CGameState.h"
#include "../lib/CStack.h"
#include "../lib/CCreatureHandler.h"
#include "../lib/battle/BattleInfo.h"
#include "../lib/GameConstants.h"
#include "../lib/CPlayerState.h"
#include "../lib/gameState/GameStatistics.h"
#include "../lib/json/JsonNode.h"
#include "../lib/ai/AiBudget.h"
#include "../lib/ai/AiCatalog.h"
#include "../lib/ai/AiConfig.h"

// TODO: as Tow suggested these template should all be part of CClient
// This will require rework spectator interface properly though

template<typename T, typename ... Args, typename ... Args2>
bool callOnlyThatInterface(CClient & cl, PlayerColor player, void (T::*ptr)(Args...), Args2 && ...args)
{
	if(vstd::contains(cl.playerint, player))
	{
		((*cl.playerint[player]).*ptr)(std::forward<Args2>(args)...);
		return true;
	}
	return false;
}

template<typename T, typename ... Args, typename ... Args2>
bool callInterfaceIfPresent(CClient & cl, PlayerColor player, void (T::*ptr)(Args...), Args2 && ...args)
{
	bool called = callOnlyThatInterface(cl, player, ptr, std::forward<Args2>(args)...);
	return called;
}

template<typename T, typename ... Args, typename ... Args2>
void callOnlyThatBattleInterface(CClient & cl, PlayerColor player, void (T::*ptr)(Args...), Args2 && ...args)
{
	if(vstd::contains(cl.battleints,player))
		((*cl.battleints[player]).*ptr)(std::forward<Args2>(args)...);

	if(cl.additionalBattleInts.count(player))
	{
		for(auto bInt : cl.additionalBattleInts[player])
			((*bInt).*ptr)(std::forward<Args2>(args)...);
	}
}

template<typename T, typename ... Args, typename ... Args2>
void callBattleInterfaceIfPresent(CClient & cl, PlayerColor player, void (T::*ptr)(Args...), Args2 && ...args)
{
	callOnlyThatInterface(cl, player, ptr, std::forward<Args2>(args)...);
}

//calls all normal interfaces and privileged ones, playerints may be updated when iterating over it, so we need a copy
template<typename T, typename ... Args, typename ... Args2>
void callAllInterfaces(CClient & cl, void (T::*ptr)(Args...), Args2 && ...args)
{
	for(auto pInt : cl.playerint)
		((*pInt.second).*ptr)(std::forward<Args2>(args)...);
}

//calls all normal interfaces and privileged ones, playerints may be updated when iterating over it, so we need a copy
template<typename T, typename ... Args, typename ... Args2>
void callBattleInterfaceIfPresentForBothSides(CClient & cl, const BattleID & battleID, void (T::*ptr)(Args...), Args2 && ...args)
{
	assert(cl.gameState().getBattle(battleID));

	if(!cl.gameState().getBattle(battleID))
	{
		logGlobal->error("Attempt to call battle interface without ongoing battle!");
		return;
	}

	callOnlyThatBattleInterface(cl, cl.gameState().getBattle(battleID)->getSide(BattleSide::ATTACKER).color, ptr, std::forward<Args2>(args)...);
	callOnlyThatBattleInterface(cl, cl.gameState().getBattle(battleID)->getSide(BattleSide::DEFENDER).color, ptr, std::forward<Args2>(args)...);
	if(settings["session"]["spectate"].Bool() && !settings["session"]["spectate-skip-battle"].Bool() && GAME->interface()->battleInt)
	{
		callOnlyThatBattleInterface(cl, PlayerColor::SPECTATOR, ptr, std::forward<Args2>(args)...);
	}
}

/// as in H3, the AI keeps playing if the prompt after its turn is left unanswered
static constexpr uint32_t aiSoloPromptTimeoutMs = 2000;

/// gosolo replaces the very interfaces a netpack visitor iterates over, so it runs after the visitor
static void requestAiSoloToggle(EAiSoloMode mode, bool ownVision = false)
{
	ENGINE->dispatchMainThread([mode, ownVision]()
	{
		if(GAME->server().client)
			GAME->server().client->toggleAiSolo(mode, ownVision);
	});
}

/// Gives control back, but never in the middle of a turn the AI is still playing
static void requestAiSoloStop()
{
	if(!settings["session"]["aiSolo"].Bool())
		return;

	const PlayerColor player = GAME->interface() ? GAME->interface()->playerID : PlayerColor::NEUTRAL;

	if(GAME->server().client && GAME->server().client->gameState().actingPlayers.count(player))
	{
		// taking over now would leave the half finished turn of the AI behind
		Settings session = settings.write["session"];
		session["aiSoloStopRequested"].Bool() = true;

		GAME->server().getGameChat().onNewSystemMessageReceived(
			LIBRARY->generaltexth->translate("vcmi.adventureMap.aiSoloStopsNextTurn"));
		return;
	}

	requestAiSoloToggle(EAiSoloMode::NONE);
}

static void showEagleEyeLearnedSpellsDialog(CClient & cl, ObjectInstanceID heroId, const std::set<SpellID> & spells, PlayerColor player)
{
	if(spells.empty())
		return;

	const auto * hero = cl.gameInfo().getHero(heroId);
	assert(hero);
	// spells learned at the start of a battle arrive with the battle window already open, which hides the info bar
	callInterfaceIfPresent(cl, player, &CGameInterface::showInfoDialog, EInfoWindowMode::MODAL, UIHelper::getEagleEyeInfoWindowText(*hero, spells), UIHelper::getSpellsComponents(spells), soundBase::soundID(0));
}

void ApplyClientNetPackVisitor::visitSetResources(SetResources & pack)
{
	//todo: inform on actual resource set transferred
	callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::receivedResource);
}

void ApplyClientNetPackVisitor::visitSetHeroExperience(SetHeroExperience & pack)
{
	const CGHeroInstance * h = cl.gameInfo().getHero(pack.id);
	if(!h)
	{
		logNetwork->error("Cannot find hero with pack.id %d", pack.id.getNum());
		return;
	}
	callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroExperienceChanged, h, pack.val);
}

void ApplyClientNetPackVisitor::visitSetPrimarySkill(SetPrimarySkill & pack)
{
	const CGHeroInstance * h = cl.gameInfo().getHero(pack.id);
	if(!h)
	{
		logNetwork->error("Cannot find hero with pack.id %d", pack.id.getNum());
		return;
	}
	callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroPrimarySkillChanged, h, pack.which, pack.val);
}

void ApplyClientNetPackVisitor::visitSetSecSkill(SetSecSkill & pack)
{
	const CGHeroInstance *h = cl.gameInfo().getHero(pack.id);
	if(!h)
	{
		logNetwork->error("Cannot find hero with pack.id %d", pack.id.getNum());
		return;
	}
	callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroSecondarySkillChanged, h, pack.which, pack.val);
}

void ApplyClientNetPackVisitor::visitHeroVisitCastle(HeroVisitCastle & pack)
{
	const CGHeroInstance *h = cl.gameInfo().getHero(pack.hid);

	if(pack.start())
	{
		callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroVisitsTown, h, gs.getTown(pack.tid));
	}
}

void ApplyClientNetPackVisitor::visitSetMana(SetMana & pack)
{
	const CGHeroInstance *h = cl.gameInfo().getHero(pack.hid);
	callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroManaPointsChanged, h);

	if(settings["session"]["headless"].Bool())
		return;

	for(auto window : ENGINE->windows().findWindows<BattleWindow>())
		window->heroManaPointsChanged(h);
}

void ApplyClientNetPackVisitor::visitSetMovePoints(SetMovePoints & pack)
{
	const CGHeroInstance *h = cl.gameInfo().getHero(pack.hid);
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);
	callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroMovePointsChanged, h);
}

void ApplyClientNetPackVisitor::visitSetResearchedSpells(SetResearchedSpells & pack)
{
	for(const auto & win : ENGINE->windows().findWindows<CMageGuildScreen>())
		win->updateSpells(pack.tid);
}

void ApplyClientNetPackVisitor::visitFoWChange(FoWChange & pack)
{
	for(auto &i : cl.playerint)
	{
		if(cl.gameInfo().getPlayerRelations(i.first, pack.player) == PlayerRelations::SAME_PLAYER && pack.waitForDialogs && GAME->interface() == i.second.get())
		{
			GAME->interface()->waitWhileDialog();
		}
		if(cl.gameInfo().getPlayerRelations(i.first, pack.player) != PlayerRelations::ENEMIES)
		{
			if(pack.mode == ETileVisibility::REVEALED)
				i.second->tileRevealed(pack.tiles);
			else
				i.second->tileHidden(pack.tiles);
		}
	}
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);
}

static void dispatchGarrisonChange(CClient & cl, ObjectInstanceID army1, ObjectInstanceID army2)
{
	auto obj1 = cl.gameInfo().tryGetObj(army1);
	if(!obj1)
	{
		logNetwork->error("Cannot find army with pack.id %d", army1.getNum());
		return;
	}

	// army affects movement, e.g. creatures that are not native to the terrain slow the hero down
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);
	callInterfaceIfPresent(cl, obj1->tempOwner, &IGameEventsReceiver::garrisonsChanged, army1, army2);

	if(army2 != ObjectInstanceID() && army2 != army1)
	{
		auto obj2 = cl.gameInfo().tryGetObj(army2);
		if(!obj2)
		{
			logNetwork->error("Cannot find army with pack.id %d", army2.getNum());
			return;
		}

		if(obj1->tempOwner != obj2->tempOwner)
			callInterfaceIfPresent(cl, obj2->tempOwner, &IGameEventsReceiver::garrisonsChanged, army1, army2);
	}
}

void ApplyClientNetPackVisitor::visitChangeStackCount(ChangeStackCount & pack)
{
	dispatchGarrisonChange(cl, pack.army, ObjectInstanceID());
}

void ApplyClientNetPackVisitor::visitSetStackType(SetStackType & pack)
{
	dispatchGarrisonChange(cl, pack.army, ObjectInstanceID());
}

void ApplyClientNetPackVisitor::visitEraseStack(EraseStack & pack)
{
	dispatchGarrisonChange(cl, pack.army, ObjectInstanceID());
}

void ApplyClientNetPackVisitor::visitSwapStacks(SwapStacks & pack)
{
	dispatchGarrisonChange(cl, pack.srcArmy, pack.dstArmy);
}

void ApplyClientNetPackVisitor::visitInsertNewStack(InsertNewStack & pack)
{
	dispatchGarrisonChange(cl, pack.army, ObjectInstanceID());
}

void ApplyClientNetPackVisitor::visitRebalanceStacks(RebalanceStacks & pack)
{
	dispatchGarrisonChange(cl, pack.srcArmy, pack.dstArmy);
}

void ApplyClientNetPackVisitor::visitBulkRebalanceStacks(BulkRebalanceStacks & pack)
{
	if(!pack.moves.empty())
	{
		auto destArmy = pack.moves[0].srcArmy == pack.moves[0].dstArmy
			? ObjectInstanceID()
			: pack.moves[0].dstArmy;
		dispatchGarrisonChange(cl, pack.moves[0].srcArmy, destArmy);
	}
}

void ApplyClientNetPackVisitor::visitPutArtifact(PutArtifact & pack)
{
	callInterfaceIfPresent(cl, cl.gameState().getOwner(pack.al.artHolder), &IGameEventsReceiver::artifactPut, pack.al);
	if(pack.askAssemble)
		callInterfaceIfPresent(cl, cl.gameState().getOwner(pack.al.artHolder), &IGameEventsReceiver::askToAssembleArtifact, pack.al);
}

void ApplyClientNetPackVisitor::visitBulkEraseArtifacts(BulkEraseArtifacts & pack)
{
	for(const auto & slotErase : pack.posPack)
		callInterfaceIfPresent(cl, cl.gameState().getOwner(pack.artHolder), &IGameEventsReceiver::artifactRemoved, ArtifactLocation(pack.artHolder, slotErase));
}

void ApplyClientNetPackVisitor::visitBulkMoveArtifacts(BulkMoveArtifacts & pack)
{
	const auto srcOwner = cl.gameState().getOwner(pack.srcArtHolder);
	const auto dstOwner = cl.gameState().getOwner(pack.dstArtHolder);
	const auto applyMove = [this, &pack, srcOwner, dstOwner](const std::vector<MoveArtifactInfo> & artsPack)
	{
		for(const auto & slotToMove : artsPack)
		{
			const auto srcLoc = ArtifactLocation(pack.srcArtHolder, slotToMove.srcPos);
			const auto dstLoc = ArtifactLocation(pack.dstArtHolder, slotToMove.dstPos);

			callInterfaceIfPresent(cl, pack.interfaceOwner, &IGameEventsReceiver::artifactMoved, srcLoc, dstLoc);
			if(slotToMove.askAssemble)
				callInterfaceIfPresent(cl, pack.interfaceOwner, &IGameEventsReceiver::askToAssembleArtifact, dstLoc);
			if(pack.interfaceOwner != dstOwner)
				callInterfaceIfPresent(cl, dstOwner, &IGameEventsReceiver::artifactMoved, srcLoc, dstLoc);
			// The owner of the source hero may be an ally trading in the same exchange window
			if(srcOwner != pack.interfaceOwner && srcOwner != dstOwner)
				callInterfaceIfPresent(cl, srcOwner, &IGameEventsReceiver::artifactMoved, srcLoc, dstLoc);
		}
	};

	size_t possibleAssemblyNumOfArts = 0;
	const auto calcPossibleAssemblyNumOfArts = [&possibleAssemblyNumOfArts](const auto & slotToMove)
	{
		if(slotToMove.askAssemble)
			possibleAssemblyNumOfArts++;
	};
	std::for_each(pack.artsPack0.cbegin(), pack.artsPack0.cend(), calcPossibleAssemblyNumOfArts);
	std::for_each(pack.artsPack1.cbegin(), pack.artsPack1.cend(), calcPossibleAssemblyNumOfArts);


	// Begin a session of bulk movement of arts. It is not necessary but useful for the client optimization.
	callInterfaceIfPresent(cl, pack.interfaceOwner, &IGameEventsReceiver::bulkArtMovementStart,
		pack.artsPack0.size() + pack.artsPack1.size(), possibleAssemblyNumOfArts);
	if(pack.interfaceOwner != dstOwner)
		callInterfaceIfPresent(cl, dstOwner, &IGameEventsReceiver::bulkArtMovementStart,
			pack.artsPack0.size() + pack.artsPack1.size(), possibleAssemblyNumOfArts);

	applyMove(pack.artsPack0);
	if(!pack.artsPack1.empty())
		applyMove(pack.artsPack1);
}

void ApplyClientNetPackVisitor::visitAssembledArtifact(AssembledArtifact & pack)
{
	callInterfaceIfPresent(cl, cl.gameState().getOwner(pack.al.artHolder), &IGameEventsReceiver::artifactAssembled, pack.al);
}

void ApplyClientNetPackVisitor::visitDisassembledArtifact(DisassembledArtifact & pack)
{
	callInterfaceIfPresent(cl, cl.gameState().getOwner(pack.al.artHolder), &IGameEventsReceiver::artifactDisassembled, pack.al);
}

void ApplyClientNetPackVisitor::visitHeroVisit(HeroVisit & pack)
{
	auto hero = cl.gameInfo().getHero(pack.heroId);
	auto obj = cl.gameInfo().tryGetObj(pack.objId);
	callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::heroVisit, hero, obj, pack.starting);
}

void ApplyClientNetPackVisitor::visitNewTurn(NewTurn & pack)
{
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);

	if(pack.newWeekNotification)
	{
		const auto & newWeek = *pack.newWeekNotification;

		std::string str = newWeek.text.toString(&GAME->translator());
		callAllInterfaces(cl, &CGameInterface::showInfoDialog, newWeek.type, str, newWeek.components,(soundBase::soundID)newWeek.soundID);
	}
}

void ApplyClientNetPackVisitor::visitGiveBonus(GiveBonus & pack)
{
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);

	switch(pack.who)
	{
	case GiveBonus::ETarget::OBJECT:
		{
			const CGHeroInstance *h = gs.getHero(pack.id.as<ObjectInstanceID>());
			if(h)
				callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroBonusChanged, h, pack.bonus, true);
		}
		break;
	case GiveBonus::ETarget::PLAYER:
		{
			callInterfaceIfPresent(cl, pack.id.as<PlayerColor>(), &IGameEventsReceiver::playerBonusChanged, pack.bonus, true);
		}
		break;
	}
}

void ApplyFirstClientNetPackVisitor::visitChangeObjPos(ChangeObjPos & pack)
{
	const CGObjectInstance *obj = gs.getObjInstance(pack.objid);
	GAME->map().onObjectFadeOut(obj, pack.initiator);
	GAME->map().waitForOngoingAnimations();
}

void ApplyClientNetPackVisitor::visitChangeObjPos(ChangeObjPos & pack)
{
	const CGObjectInstance *obj = gs.getObjInstance(pack.objid);
	GAME->map().onObjectFadeIn(obj, pack.initiator);
	GAME->map().waitForOngoingAnimations();
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);
}

namespace
{
/// Outcome of every player whose game has ended, for the results file (VCMI_RESULTS_FILE)
struct PlayerOutcome
{
	std::string outcome; // "won", "lost" or "draw" (day limit reached)
	int day = 0;
};
std::map<PlayerColor, PlayerOutcome> endedPlayers;
StatisticDataSet lastStatistic;

struct BattleSideSummary
{
	PlayerColor color = PlayerColor::CANNOT_DETERMINE;
	std::vector<std::pair<std::string, int>> surviving;
	std::vector<std::pair<std::string, int>> casualties;
	std::vector<std::pair<std::string, int>> casualtiesTranslated;
	int64_t initialAiValue = 0;
	int64_t aiValueLost = 0;
};

struct LastBattleSummary
{
	bool valid = false;
	std::string winner; // "attacker", "defender", "draw"
	std::string winnerColor;
	std::string resultType; // "normal", "retreat", "surrender"
	int rounds = 0;
	std::array<BattleSideSummary, 2> sides;
};
LastBattleSummary lastBattleSummary;

void recordBattleSummary(const BattleInfo * battle, const BattleResult & pack)
{
	lastBattleSummary = LastBattleSummary{};
	if(!battle)
		return;

	lastBattleSummary.valid = true;
	lastBattleSummary.rounds = std::max(0, battle->getRound());
	switch(pack.result)
	{
	case EBattleResult::NORMAL:
		lastBattleSummary.resultType = "normal";
		break;
	case EBattleResult::ESCAPE:
		lastBattleSummary.resultType = "retreat";
		break;
	case EBattleResult::SURRENDER:
		lastBattleSummary.resultType = "surrender";
		break;
	default:
		lastBattleSummary.resultType = "normal";
		break;
	}
	if(pack.winner == BattleSide::ATTACKER)
	{
		lastBattleSummary.winner = "attacker";
		lastBattleSummary.winnerColor = battle->getSide(BattleSide::ATTACKER).color.toString();
	}
	else if(pack.winner == BattleSide::DEFENDER)
	{
		lastBattleSummary.winner = "defender";
		lastBattleSummary.winnerColor = battle->getSide(BattleSide::DEFENDER).color.toString();
	}
	else
	{
		lastBattleSummary.winner = "draw";
		lastBattleSummary.winnerColor = "draw";
	}

	for(int sideIdx = 0; sideIdx < 2; ++sideIdx)
	{
		const BattleSide side = sideIdx == 0 ? BattleSide::ATTACKER : BattleSide::DEFENDER;
		BattleSideSummary & summary = lastBattleSummary.sides[sideIdx];
		summary.color = battle->getSide(side).color;

		std::map<CreatureID, int> survivedCounts;
		for(const auto & stackPtr : battle->stacks)
		{
			const CStack * stack = stackPtr.get();
			if(!stack || stack->unitSide() != side)
				continue;
			if(stack->unitSlot() == SlotID::WAR_MACHINES_SLOT || stack->unitSlot() == SlotID::ARROW_TOWERS_SLOT || stack->isClone())
				continue;
			if(stack->alive() && stack->getCount() > 0)
				survivedCounts[stack->creatureId()] += stack->getCount();
		}

		for(const auto & [cid, count] : survivedCounts)
		{
			if(count <= 0)
				continue;
			const auto * creature = cid.toCreature();
			const std::string key = creature ? creature->getJsonKey() : CreatureID::encode(cid.getNum());
			summary.surviving.emplace_back(key, count);
			if(creature)
				summary.initialAiValue += static_cast<int64_t>(creature->getAIValue()) * count;
		}

		for(const auto & [cid, count] : pack.casualties[side])
		{
			if(count <= 0 || cid == CreatureID::ARROW_TOWERS)
				continue;
			const auto * creature = cid.toCreature();
			if(creature && creature->hasBonusOfType(BonusType::SIEGE_WEAPON))
				continue;
			const std::string key = creature ? creature->getJsonKey() : CreatureID::encode(cid.getNum());
			const std::string display = creature ? (count == 1 ? creature->getNameSingularTranslated() : creature->getNamePluralTranslated()) : key;
			summary.casualties.emplace_back(key, count);
			summary.casualtiesTranslated.emplace_back(display, count);
			if(creature)
			{
				const int64_t lostVal = static_cast<int64_t>(creature->getAIValue()) * count;
				summary.aiValueLost += lostVal;
				summary.initialAiValue += lostVal;
			}
		}
	}
}

/// Days the results file reports each player's strength for
const std::vector<int> STRENGTH_CHECKPOINT_DAYS = {7, 14, 21, 28, 42, 56, 84};

JsonNode resourcesToJson(const TResources & resources)
{
	JsonNode result;
	result.Struct();
	for(const auto & [resource, amount] : resources)
		result[GameResID::encode(resource.getNum())].Integer() = amount;
	return result;
}

void writeResultsFile(CClient & cl, const CGameState & gs)
{
	const char * path = std::getenv("VCMI_RESULTS_FILE");
	if(!path)
		return;

	JsonNode results;
	results["day"].Integer() = gs.day;
	if(lastBattleSummary.valid && gs.getMap().battleOnly)
	{
		results["end_reason"].String() = lastBattleSummary.winner == "draw" ? "draw" : "victory";
	}
	else
	{
		bool anyWinner = false;
		bool anyDraw = false;
		for(const auto & [color, outcome] : endedPlayers)
		{
			anyWinner |= outcome.outcome == "won";
			anyDraw |= outcome.outcome == "draw";
		}
		results["end_reason"].String() = anyWinner ? "victory" : (anyDraw ? "day_cap" : "all_lost");
	}

	results["players"].Vector();
	for(const auto & [color, playerState] : gs.players)
	{
		if(!color.isValidPlayer())
			continue;
		JsonNode entry;
		entry["color"].String() = color.toString();
		auto ended = endedPlayers.find(color);
		if(lastBattleSummary.valid && gs.getMap().battleOnly)
		{
			if(lastBattleSummary.winner == "draw")
				entry["outcome"].String() = "draw";
			else
				entry["outcome"].String() = (lastBattleSummary.winnerColor == color.toString()) ? "won" : "lost";
		}
		else
			entry["outcome"].String() = ended != endedPlayers.end() ? ended->second.outcome : "unknown";
		entry["ended_day"].Integer() = ended != endedPlayers.end() ? ended->second.day : gs.day;
		auto interface = cl.playerint.find(color);
		entry["controller"].String() = interface != cl.playerint.end() && interface->second ? interface->second->dllName : "";
		const auto & playerInfos = gs.getStartInfo()->playerInfos;
		if(auto playerSettings = playerInfos.find(color); playerSettings != playerInfos.end() && !playerSettings->second.opponent.empty())
			entry["opponent"].String() = playerSettings->second.opponent;
		if(interface != cl.playerint.end())
			if(auto reporter = std::dynamic_pointer_cast<AiRouter::IAiResultsReporter>(interface->second))
				entry["ai"] = reporter->aiResults();

		// Last statistics row recorded for this player
		const StatisticDataSetEntry * last = nullptr;
		for(const auto & row : lastStatistic.data)
			if(row.player == color && (!last || row.day >= last->day))
				last = &row;
		if(last)
		{
			JsonNode stats;
			stats["day"].Integer() = last->day;
			stats["heroes"].Integer() = last->numberHeroes;
			stats["towns"].Integer() = last->numberTowns;
			stats["dwellings"].Integer() = last->numberDwellings;
			stats["artifacts"].Integer() = last->numberArtifacts;
			stats["army_strength"].Integer() = last->armyStrength;
			stats["total_experience"].Integer() = last->totalExperience;
			stats["max_hero_level"].Integer() = last->maxHeroLevel;
			stats["income"].Integer() = last->income;
			stats["map_explored"].Float() = last->mapExploredRatio;
			stats["town_built_ratio"].Float() = last->townBuiltRatio;
			stats["score"].Integer() = last->score;
			int mines = 0;
			for(const auto & [resource, count] : last->numMines)
				mines += count;
			stats["mines"].Integer() = mines;
			stats["battles_neutral"].Integer() = last->numBattlesNeutral;
			stats["battles_won_neutral"].Integer() = last->numWinBattlesNeutral;
			stats["battles_player"].Integer() = last->numBattlesPlayer;
			stats["battles_won_player"].Integer() = last->numWinBattlesPlayer;
			stats["resources"] = resourcesToJson(last->resources);
			entry["stats"] = stats;
		}
		// Strength at fixed days, for comparing players who did not survive to the end (eval batches)
		for(const auto & row : lastStatistic.data)
		{
			if(row.player != color || !vstd::contains(STRENGTH_CHECKPOINT_DAYS, row.day))
				continue;
			JsonNode & point = entry["strength_by_day"][std::to_string(row.day)];
			point["army_strength"].Integer() = row.armyStrength;
			point["income"].Integer() = row.income;
			point["towns"].Integer() = row.numberTowns;
			point["heroes"].Integer() = row.numberHeroes;
			point["score"].Integer() = row.score;
			point["map_explored"].Float() = row.mapExploredRatio;
		}
		results["players"].Vector().push_back(entry);
	}

	// Battle-only mode summary (W14)
	if(lastBattleSummary.valid)
	{
		JsonNode battleNode;
		battleNode["winner"].String() = lastBattleSummary.winner;
		battleNode["winner_color"].String() = lastBattleSummary.winnerColor;
		battleNode["result"].String() = lastBattleSummary.resultType;
		battleNode["rounds"].Integer() = lastBattleSummary.rounds;

		static const std::array<std::string, 2> sideKeys = {"attacker", "defender"};
		for(int sideIdx = 0; sideIdx < 2; ++sideIdx)
		{
			const BattleSideSummary & s = lastBattleSummary.sides[sideIdx];
			JsonNode & sideNode = battleNode[sideKeys[sideIdx]];
			sideNode["color"].String() = s.color.toString();
			sideNode["initial_ai_value"].Integer() = s.initialAiValue;
			sideNode["ai_value_lost"].Integer() = s.aiValueLost;
			sideNode["loss_ratio"].Float() = s.initialAiValue > 0 ? static_cast<double>(s.aiValueLost) / static_cast<double>(s.initialAiValue) : 0.0;
			sideNode["surviving"].Vector();
			for(const auto & [creatureKey, count] : s.surviving)
			{
				JsonNode st;
				st["creature"].String() = creatureKey;
				st["count"].Integer() = count;
				sideNode["surviving"].Vector().push_back(st);
			}
			sideNode["casualties"].Vector();
			for(const auto & [creatureKey, count] : s.casualties)
			{
				JsonNode st;
				st["creature"].String() = creatureKey;
				st["count"].Integer() = count;
				sideNode["casualties"].Vector().push_back(st);
			}
		}
		results["battle"] = battleNode;
	}

	// Spend of the model players, and the settings they ran with (keys only as "set" or "missing")
	if(auto budget = AiRouter::GameBudget::current())
	{
		results["ai_budget"] = budget->toJson();
		results["ai_config"] = AiRouter::AiConfig::load().toJson();
	}

	std::ofstream out(path, std::ios::trunc);
	out << results.toString();
	logGlobal->info("Wrote game results to %s", path);
}
}

void ApplyClientNetPackVisitor::visitPlayerEndsGame(PlayerEndsGame & pack)
{
	endedPlayers[pack.player] = {
		pack.victoryLossCheckResult.victory() ? "won" : (pack.victoryLossCheckResult.loss() ? "lost" : "draw"),
		static_cast<int>(gs.day)
	};
	if(!pack.statistic.data.empty())
		lastStatistic = pack.statistic;

	callAllInterfaces(cl, &IGameEventsReceiver::gameOver, pack.player, pack.victoryLossCheckResult);

	const bool autoTestMode = !settings["session"]["testmap"].isNull()
		|| !settings["session"]["testsave"].isNull()
		|| !settings["session"]["battle"].isNull();

	if(autoTestMode)
	{
		// In auto testing mode (--testmap, --testsave, --battle) write results and close once every player has ended
		bool allPlayersEndedGame = std::none_of(gs.players.begin(), gs.players.end(), [](const auto & player)
		{
			return player.second.status == EPlayerStatus::INGAME;
		});
		if(allPlayersEndedGame)
		{
			logAi->info("All players have ended the game. Ending game.");
			writeResultsFile(cl, gs);

			if(const char * shot = std::getenv("VCMI_BATTLE_RESULT_SCREENSHOT"); shot && std::string(shot) == "1" && ENGINE && lastBattleSummary.valid && gs.getMap().battleOnly)
			{
				BattleLabOutcome out;
				out.rounds = lastBattleSummary.rounds;
				out.winnerText = LIBRARY->generaltexth->translate(
					lastBattleSummary.winner == "attacker" ? "vcmi.lobby.battleLab.result.attacker"
					: (lastBattleSummary.winner == "defender" ? "vcmi.lobby.battleLab.result.defender" : "vcmi.lobby.battleLab.result.draw"));
				if(gs.getStartInfo() && gs.getStartInfo()->battleOnlyModeStartInfo)
					out.setup = std::make_shared<BattleOnlyModeStartInfo>(*gs.getStartInfo()->battleOnlyModeStartInfo);
				auto budget = AiRouter::GameBudget::current();
				const auto budgetPlayers = budget ? budget->players() : std::map<std::string, AiRouter::PlayerSpend>{};
				for(int s = 0; s < 2; ++s)
				{
					const auto & src = lastBattleSummary.sides[s];
					auto & dst = out.sides[s];
					dst.label = LIBRARY->generaltexth->translate(s == 0 ? "vcmi.lobby.battleLab.result.attacker" : "vcmi.lobby.battleLab.result.defender");
					dst.casualties = src.casualtiesTranslated;
					dst.aiValueLost = src.aiValueLost;
					auto psIt = gs.getStartInfo()->playerInfos.find(src.color);
					dst.controllerName = (psIt != gs.getStartInfo()->playerInfos.end() && !psIt->second.opponent.empty())
						? AiRouter::displayName(psIt->second.opponent) : "BattleAI";
					auto spendIt = budgetPlayers.find(src.color.toString());
					if(spendIt != budgetPlayers.end())
					{
						dst.isModel = true;
						dst.calls = spendIt->second.calls;
						dst.costUsd = spendIt->second.usage.costUsd;
						dst.avgLatencyMs = spendIt->second.calls > 0 ? spendIt->second.latency.count() / spendIt->second.calls : 0;
					}
				}
				lastBattleSummary.valid = false;
				if(adventureInt)
				{
					ENGINE->windows().popWindows(ENGINE->windows().count());
					adventureInt.reset();
				}
				GAME->server().endGameplay();
				if(GAME->mainmenu())
					GAME->mainmenu()->menu->switchToTab("main");
				ENGINE->windows().createAndPushWindow<BattleLabResultWindow>(std::move(out));
				std::thread([]()
				{
					std::this_thread::sleep_for(std::chrono::seconds(2));
					if(ENGINE)
						ENGINE->dispatchMainThread([](){ ENGINE->screenHandler().screenShot(); });
					std::this_thread::sleep_for(std::chrono::seconds(1));
					if(ENGINE)
						ENGINE->dispatchMainThread([](){ GAME->onShutdownRequested(false); });
				}).detach();
				return;
			}

			GAME->onShutdownRequested(settings["session"]["spectate"].Bool()); // if spectator is active ask to close client or not
			return;
		}
		if(pack.silentEnd)
			return;
	}

	bool localHumanWinsGame = vstd::contains(cl.playerint, pack.player) && cl.gameInfo().getPlayerState(pack.player)->human && pack.victoryLossCheckResult.victory();
	bool lastHumanEndsGame = GAME->server().howManyPlayerInterfaces() == 1 && vstd::contains(cl.playerint, pack.player) && cl.gameInfo().getPlayerState(pack.player)->human && !settings["session"]["spectate"].Bool();

	if(lastHumanEndsGame || localHumanWinsGame || pack.silentEnd)
	{
		std::optional<BattleLabOutcome> battleLabOutcome;
		if(pack.silentEnd && gs.getMap().battleOnly && lastBattleSummary.valid && ENGINE && !settings["session"]["headless"].Bool())
		{
			BattleLabOutcome out;
			out.rounds = lastBattleSummary.rounds;
			if(lastBattleSummary.winner == "attacker")
				out.winnerText = LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.result.attacker");
			else if(lastBattleSummary.winner == "defender")
				out.winnerText = LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.result.defender");
			else
				out.winnerText = LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.result.draw");

			if(gs.getStartInfo() && gs.getStartInfo()->battleOnlyModeStartInfo)
				out.setup = std::make_shared<BattleOnlyModeStartInfo>(*gs.getStartInfo()->battleOnlyModeStartInfo);

			auto budget = AiRouter::GameBudget::current();
			const auto budgetPlayers = budget ? budget->players() : std::map<std::string, AiRouter::PlayerSpend>{};
			const auto & playerInfos = gs.getStartInfo()->playerInfos;

			for(int s = 0; s < 2; ++s)
			{
				const auto & src = lastBattleSummary.sides[s];
				auto & dst = out.sides[s];
				dst.label = LIBRARY->generaltexth->translate(s == 0 ? "vcmi.lobby.battleLab.result.attacker" : "vcmi.lobby.battleLab.result.defender");
				dst.casualties = src.casualtiesTranslated;
				dst.aiValueLost = src.aiValueLost;

				auto psIt = playerInfos.find(src.color);
				if(psIt != playerInfos.end())
				{
					if(psIt->second.isControlledByHuman())
						dst.controllerName = LIBRARY->generaltexth->translate("vcmi.lobby.battleLab.controller.human");
					else if(!psIt->second.opponent.empty())
					{
						dst.controllerName = AiRouter::displayName(psIt->second.opponent);
						if(auto parsed = AiRouter::OpponentId::parse(psIt->second.opponent); parsed && parsed->isModel())
							dst.isModel = true;
					}
					else
						dst.controllerName = "BattleAI";
				}
				auto spendIt = budgetPlayers.find(src.color.toString());
				if(spendIt != budgetPlayers.end())
				{
					dst.isModel = true;
					dst.calls = spendIt->second.calls;
					dst.costUsd = spendIt->second.usage.costUsd;
					dst.avgLatencyMs = spendIt->second.calls > 0 ? spendIt->second.latency.count() / spendIt->second.calls : 0;
				}
			}
			battleLabOutcome = std::move(out);
			lastBattleSummary.valid = false;
		}

		if(adventureInt)
		{
			ENGINE->windows().popWindows(ENGINE->windows().count());
			adventureInt.reset();
		}

		if(!pack.silentEnd)
			GAME->server().showHighScoresAndEndGameplay(pack.player, pack.victoryLossCheckResult.victory(), pack.statistic);
		else
		{
			GAME->server().endGameplay();
			if(GAME->mainmenu())
				GAME->mainmenu()->menu->switchToTab("main");
			if(battleLabOutcome)
			{
				ENGINE->windows().createAndPushWindow<BattleLabResultWindow>(std::move(*battleLabOutcome));
			}
		}
	}
}

void ApplyClientNetPackVisitor::visitRemoveBonus(RemoveBonus & pack)
{
	switch(pack.who)
	{
	case GiveBonus::ETarget::OBJECT:
		{
			const CGHeroInstance *h = gs.getHero(pack.whoID.as<ObjectInstanceID>());
			if(h)
				callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroBonusChanged, h, pack.bonus, false);
		}
		break;
	case GiveBonus::ETarget::PLAYER:
		{
			//const PlayerState *p = gs.getPlayerState(pack.id);
			callInterfaceIfPresent(cl, pack.whoID.as<PlayerColor>(), &IGameEventsReceiver::playerBonusChanged, pack.bonus, false);
		}
		break;
	}
}

void ApplyFirstClientNetPackVisitor::visitRemoveObject(RemoveObject & pack)
{
	const CGObjectInstance *o = cl.gameInfo().tryGetObj(pack.objectID);
	if(!o)
		return;
	const auto * h = dynamic_cast<const CGHeroInstance*>(o);

	GAME->map().onObjectFadeOut(o, pack.initiator);
	if (h && h->inBoat())
	{
		GAME->map().waitForOngoingAnimations();
		GAME->map().onObjectFadeOut(h->getBoat(), pack.initiator);
	}

	//notify interfaces about removal
	for(auto i=cl.playerint.begin(); i!=cl.playerint.end(); i++)
	{
		//below line contains little cheat for AI so it will be aware of deletion of enemy heroes that moved or got re-covered by FoW
		//TODO: loose requirements as next AI related crashes appear, for example another pack.player collects object that got re-covered by FoW, unsure if AI code workarounds this
		const auto * playerState = cl.gameInfo().tryGetPlayerState(i->first);
		if(gs.isVisibleFor(o, i->first) || (playerState && !playerState->human && o->ID == Obj::HERO && o->tempOwner != i->first))
		{
			i->second->objectRemoved(o, pack.initiator);
			if (h && h->inBoat())
				i->second->objectRemoved(h->getBoat(), pack.initiator);
		}
	}

	GAME->map().waitForOngoingAnimations();
}

void ApplyClientNetPackVisitor::visitRemoveObject(RemoveObject & pack)
{
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);

	for(auto i=cl.playerint.begin(); i!=cl.playerint.end(); i++)
		i->second->objectRemovedAfter();
}

void ApplyFirstClientNetPackVisitor::visitTryMoveHero(TryMoveHero & pack)
{
	const CGHeroInstance *h = gs.getHero(pack.id);

	switch (pack.result)
	{
		case TryMoveHero::EMBARK:
			GAME->map().onBeforeHeroEmbark(h, pack.start, pack.end);
			GAME->map().waitForOngoingAnimations(); // required - hero must play fade-out animation on his pre-embark position
			break;
		case TryMoveHero::TELEPORTATION:
			GAME->map().onBeforeHeroTeleported(h, pack.start, pack.end);
			break;
		case TryMoveHero::DISEMBARK:
			GAME->map().onBeforeHeroDisembark(h, pack.start, pack.end);
			break;
	}
}

void ApplyClientNetPackVisitor::visitTryMoveHero(TryMoveHero & pack)
{
	const CGHeroInstance *h = cl.gameInfo().getHero(pack.id);
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);

	switch(pack.result)
	{
		case TryMoveHero::SUCCESS:
			GAME->map().onHeroMoved(h, pack.start, pack.end);
			break;
		case TryMoveHero::EMBARK:
			GAME->map().onAfterHeroEmbark(h, pack.start, pack.end);
			break;
		case TryMoveHero::TELEPORTATION:
			GAME->map().onAfterHeroTeleported(h, pack.start, pack.end);
			break;
		case TryMoveHero::DISEMBARK:
			GAME->map().onAfterHeroDisembark(h, pack.start, pack.end);
			break;
	}

	PlayerColor player = h->tempOwner;

	for(auto &i : cl.playerint)
		if(cl.gameInfo().getPlayerRelations(i.first, player) != PlayerRelations::ENEMIES)
			i.second->tileRevealed(pack.fowRevealed);

	for(auto i=cl.playerint.begin(); i!=cl.playerint.end(); i++)
	{
		if(i->first != PlayerColor::SPECTATOR && gs.checkForStandardLoss(i->first)) // Do not notify vanquished pack.player's interface
			continue;

		if(gs.isVisibleFor(h->convertToVisitablePos(pack.start), i->first)
			|| gs.isVisibleFor(h->convertToVisitablePos(pack.end), i->first))
		{
			// pack.src and pack.dst of enemy hero move may be not visible => 'verbose' should be false
			const bool verbose = cl.gameInfo().getPlayerRelations(i->first, player) != PlayerRelations::ENEMIES;
			i->second->heroMoved(pack, verbose);
		}
	}

	GAME->map().waitForOngoingAnimations();
}

void ApplyClientNetPackVisitor::visitNewStructures(NewStructures & pack)
{
	const CGTownInstance *town = gs.getTown(pack.tid);
	for(const auto & id : pack.bid)
	{
		callInterfaceIfPresent(cl, town->getOwner(), &IGameEventsReceiver::buildChanged, town, id, 1);
	}

	// invalidate section of map view with our object and force an update
	GAME->map().onObjectInstantRemove(town, town->getOwner());
	GAME->map().onObjectInstantAdd(town, town->getOwner());
}

void ApplyClientNetPackVisitor::visitRazeStructures(RazeStructures & pack)
{
	const CGTownInstance * town = gs.getTown(pack.tid);
	for(const auto & id : pack.bid)
	{
		callInterfaceIfPresent(cl, town->getOwner(), &IGameEventsReceiver::buildChanged, town, id, 2);
	}

	// invalidate section of map view with our object and force an update
	GAME->map().onObjectInstantRemove(town, town->getOwner());
	GAME->map().onObjectInstantAdd(town, town->getOwner());
}

void ApplyClientNetPackVisitor::visitSetAvailableCreatures(SetAvailableCreatures & pack)
{
	const CGDwelling * dw = static_cast<const CGDwelling*>(cl.gameInfo().getObj(pack.tid));

	PlayerColor p;
	if(dw->ID == Obj::WAR_MACHINE_FACTORY) //War Machines Factory is not flaggable, it's "owned" by visitor
		p = cl.gameInfo().getObjInstance(cl.gameInfo().getTile(dw->visitablePos())->visitableObjects.back())->getOwner();
	else
		p = dw->tempOwner;

	callInterfaceIfPresent(cl, p, &IGameEventsReceiver::availableCreaturesChanged, dw);
}

void ApplyClientNetPackVisitor::visitChangeSpells(ChangeSpells & pack)
{
	if(!pack.learn || pack.spells.empty())
		return;

	const auto * hero = cl.gameInfo().getHero(pack.hid);
	if(!hero)
		return;

	if (pack.eagleEyeBonus)
		showEagleEyeLearnedSpellsDialog(cl, pack.hid, pack.spells, hero->tempOwner);
}

void ApplyClientNetPackVisitor::visitSetHeroesInTown(SetHeroesInTown & pack)
{
	const CGTownInstance * t = gs.getTown(pack.tid);
	const CGHeroInstance * hGarr  = gs.getHero(pack.garrison);
	const CGHeroInstance * hVisit = gs.getHero(pack.visiting);

	//inform all players that see this object
	for(auto i = cl.playerint.cbegin(); i != cl.playerint.cend(); ++i)
	{
		if(!i->first.isValidPlayer())
			continue;

		if(gs.isVisibleFor(t, i->first) ||
			(hGarr && gs.isVisibleFor(hGarr, i->first)) ||
			(hVisit && gs.isVisibleFor(hVisit, i->first)))
		{
			cl.playerint[i->first]->heroInGarrisonChange(t);
		}
	}
}

void ApplyClientNetPackVisitor::visitHeroRecruited(HeroRecruited & pack)
{
	const auto * h = gs.getMap().getHero(pack.hid);
	if(h->getHeroTypeID() != pack.hid)
	{
		logNetwork->error("Something wrong with hero recruited!");
	}

	if(callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroCreated, h))
	{
		if(const CGTownInstance *t = gs.getTown(pack.tid))
			callInterfaceIfPresent(cl, h->getOwner(), &IGameEventsReceiver::heroInGarrisonChange, t);
	}
	GAME->map().onObjectInstantAdd(h, h->getOwner());
}

void ApplyClientNetPackVisitor::visitGiveHero(GiveHero & pack)
{
	const CGHeroInstance *h = gs.getHero(pack.id);
	GAME->map().onObjectInstantAdd(h, h->getOwner());
	callInterfaceIfPresent(cl, h->tempOwner, &IGameEventsReceiver::heroCreated, h);
}

void ApplyFirstClientNetPackVisitor::visitGiveHero(GiveHero & pack)
{
}

void ApplyClientNetPackVisitor::visitInfoWindow(InfoWindow & pack)
{
	std::string str = pack.text.toString(&GAME->translator());
	if(pack.journalInfo)
		callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::scenarioEventJournalChanged);

	if(!callInterfaceIfPresent(cl, pack.player, &CGameInterface::showInfoDialog, pack.type, str, pack.components,(soundBase::soundID)pack.soundID))
		logNetwork->warn("We received InfoWindow for not our player...");
}

void ApplyFirstClientNetPackVisitor::visitSetObjectProperty(SetObjectProperty & pack)
{
	//inform all players that see this object
	for(auto it = cl.playerint.cbegin(); it != cl.playerint.cend(); ++it)
	{
		if(gs.isVisibleFor(gs.getObjInstance(pack.id), it->first))
			callInterfaceIfPresent(cl, it->first, &IGameEventsReceiver::beforeObjectPropertyChanged, &pack);
	}

	// invalidate section of map view with our object and force an update with new flag color
	if(pack.what == ObjProperty::OWNER)
	{
		auto object = gs.getObjInstance(pack.id);
		GAME->map().onObjectInstantRemove(object, object->getOwner());
	}
}

void ApplyClientNetPackVisitor::visitSetObjectProperty(SetObjectProperty & pack)
{
	//inform all players that see this object
	for(auto it = cl.playerint.cbegin(); it != cl.playerint.cend(); ++it)
	{
		if(gs.isVisibleFor(gs.getObjInstance(pack.id), it->first))
			callInterfaceIfPresent(cl, it->first, &IGameEventsReceiver::objectPropertyChanged, &pack);
	}

	// invalidate section of map view with our object and force an update with new flag color
	if(pack.what == ObjProperty::OWNER)
	{
		auto object = gs.getObjInstance(pack.id);
		GAME->map().onObjectInstantAdd(object, object->getOwner());
	}
}

void ApplyClientNetPackVisitor::visitHeroLevelUp(HeroLevelUp & pack)
{
	const CGHeroInstance * hero = cl.gameInfo().getHero(pack.heroId);
	assert(hero);
	callOnlyThatInterface(cl, pack.player, &CGameInterface::heroGotLevel, hero, pack.primskill, pack.skills, pack.moreLevelsFollow, pack.questionID);
}

void ApplyClientNetPackVisitor::visitCommanderLevelUp(CommanderLevelUp & pack)
{
	const CGHeroInstance * hero = cl.gameInfo().getHero(pack.heroId);
	assert(hero);
	const auto & commander = hero->getCommander();
	assert(commander);
	assert(commander->getArmy()); //is it possible for Commander to exist beyond armed instance?
	callOnlyThatInterface(cl, pack.player, &CGameInterface::commanderGotLevel, commander, pack.skills, pack.moreLevelsFollow, pack.questionID);
}

void ApplyClientNetPackVisitor::visitBlockingDialog(BlockingDialog & pack)
{
	std::string str = pack.text.toString(&GAME->translator());

	if(!callOnlyThatInterface(cl, pack.player, &CGameInterface::showBlockingDialog, str, pack.components, pack.questionID, (soundBase::soundID)pack.soundID, pack.selection(), pack.cancel(), pack.safeToAutoaccept()))
		logNetwork->warn("We received YesNoDialog for not our player...");
}

void ApplyClientNetPackVisitor::visitGarrisonDialog(GarrisonDialog & pack)
{
	const CGHeroInstance *h = cl.gameInfo().getHero(pack.hid);
	const CArmedInstance *obj = static_cast<const CArmedInstance*>(cl.gameInfo().getObj(pack.objid));

	callOnlyThatInterface(cl, h->getOwner(), &CGameInterface::showGarrisonDialog, obj, h, pack.questionID, pack.customTitle);
}

void ApplyClientNetPackVisitor::visitExchangeDialog(ExchangeDialog & pack)
{
	callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::heroExchangeStarted, pack.hero1, pack.hero2, pack.questionID);
}

void ApplyClientNetPackVisitor::visitTeleportDialog(TeleportDialog & pack)
{
	const CGHeroInstance *h = cl.gameInfo().getHero(pack.hero);
	callOnlyThatInterface(cl, h->getOwner(), &CGameInterface::showTeleportDialog, h, pack.channel, pack.exits, pack.impassable, pack.questionID);
}

void ApplyClientNetPackVisitor::visitMapObjectSelectDialog(MapObjectSelectDialog & pack)
{
	callOnlyThatInterface(cl, pack.player, &CGameInterface::showMapObjectSelectDialog, pack.questionID, pack.icon, pack.title, pack.description, pack.objects);
}

void ApplyFirstClientNetPackVisitor::visitBattleStart(BattleStart & pack)
{
	// Cannot use the usual code because curB is not set yet
	callOnlyThatBattleInterface(cl, pack.info->getSide(BattleSide::ATTACKER).color, &IBattleEventsReceiver::battleStartBefore, pack.battleID, pack.info->getSideArmy(BattleSide::ATTACKER), pack.info->getSideArmy(BattleSide::DEFENDER),
		pack.info->tile, pack.info->getSideHero(BattleSide::ATTACKER), pack.info->getSideHero(BattleSide::DEFENDER));
	callOnlyThatBattleInterface(cl, pack.info->getSide(BattleSide::DEFENDER).color, &IBattleEventsReceiver::battleStartBefore, pack.battleID, pack.info->getSideArmy(BattleSide::ATTACKER), pack.info->getSideArmy(BattleSide::DEFENDER),
		pack.info->tile, pack.info->getSideHero(BattleSide::ATTACKER), pack.info->getSideHero(BattleSide::DEFENDER));
	callOnlyThatBattleInterface(cl, PlayerColor::SPECTATOR, &IBattleEventsReceiver::battleStartBefore, pack.battleID, pack.info->getSideArmy(BattleSide::ATTACKER), pack.info->getSideArmy(BattleSide::DEFENDER),
		pack.info->tile, pack.info->getSideHero(BattleSide::ATTACKER), pack.info->getSideHero(BattleSide::DEFENDER));
}

void ApplyClientNetPackVisitor::visitBattleStart(BattleStart & pack)
{
	cl.battleStarted(pack.battleID);
}

void ApplyFirstClientNetPackVisitor::visitBattleNextRound(BattleNextRound & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleNewRoundFirst, pack.battleID);
}

void ApplyClientNetPackVisitor::visitBattleNextRound(BattleNextRound & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleNewRound, pack.battleID);
}

void ApplyClientNetPackVisitor::visitBattleTacticsEnded(BattleTacticsEnded & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleTacticsEnded, pack.battleID);
}

void ApplyClientNetPackVisitor::visitBattleSetActiveStack(BattleSetActiveStack & pack)
{
	if(pack.reason == BattleUnitTurnReason::AUTOMATIC_ACTION)
		return;

	const auto * battle = gs.getBattle(pack.battleID);
	const CStack * activated = battle->battleGetStackByID(pack.stack);

	cl.startPlayerBattleAction(pack.battleID, battle->battleGetOwner(activated));
}

void ApplyClientNetPackVisitor::visitBattleLogMessage(BattleLogMessage & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleLogMessage, pack.battleID, pack.lines);
}

void ApplyClientNetPackVisitor::visitBattleAnimationPlayed(BattleAnimationPlayed & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleAnimationPlayed, pack.battleID, pack);
}

void ApplyClientNetPackVisitor::visitBattleTriggerEffect(BattleTriggerEffect & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleTriggerEffect, pack.battleID, pack);
}

void ApplyFirstClientNetPackVisitor::visitBattleUpdateGateState(BattleUpdateGateState & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleGateStateChanged, pack.battleID, pack.state);
}

void ApplyFirstClientNetPackVisitor::visitBattleResult(BattleResult & pack)
{
	recordBattleSummary(gs.getBattle(pack.battleID), pack);
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleEnd, pack.battleID, &pack, pack.questionID);
	cl.battleFinished(pack.battleID);
}

void ApplyFirstClientNetPackVisitor::visitBattleStackMoved(BattleStackMoved & pack)
{
	const CStack * movedStack = gs.getBattle(pack.battleID)->battleGetStackByID(pack.stack);
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleStackMoved, pack.battleID, movedStack, pack.tilesToMove, pack.distance, pack.teleporting);
}

void ApplyFirstClientNetPackVisitor::visitBattleAttack(BattleAttack & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleAttack, pack.battleID, &pack);

	// battleStacksAttacked should be executed before BattleAttack.applyGs() to play animation before damaging unit
	// so this has to be here instead of ApplyClientNetPackVisitor::visitBattleAttack()
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleStacksAttacked, pack.battleID, pack.bsa, pack.shot());
}

void ApplyClientNetPackVisitor::visitBattleAttack(BattleAttack & pack)
{
}

void ApplyFirstClientNetPackVisitor::visitStartAction(StartAction & pack)
{
	cl.currentBattleAction = std::make_unique<BattleAction>(pack.ba);
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::actionStarted, pack.battleID, pack.ba);
}

void ApplyClientNetPackVisitor::visitBattleSpellCast(BattleSpellCast & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleSpellCast, pack.battleID, &pack);
}

void ApplyClientNetPackVisitor::visitSetStackEffect(SetStackEffect & pack)
{
	//informing about effects
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleStacksEffectsSet, pack.battleID, pack);
}

void ApplyFirstClientNetPackVisitor::visitStacksInjured(StacksInjured & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleStacksAttacked, pack.battleID, pack.stacks, false);
}

void ApplyClientNetPackVisitor::visitBattleResultsApplied(BattleResultsApplied & pack)
{
	showEagleEyeLearnedSpellsDialog(cl, pack.learnedSpells.hid, pack.learnedSpells.spells, pack.victor);

	if(!pack.movingArtifacts.empty())
	{
		const auto * artSet = cl.gameState().getArtSet(ArtifactLocation(pack.movingArtifacts.front().dstArtHolder));
		assert(artSet);
		std::vector<Component> artComponents;
		for(const auto & artPack : pack.movingArtifacts)
		{
			auto packComponents = UIHelper::getArtifactsComponents(*artSet, artPack.artsPack0);
			artComponents.insert(artComponents.end(), std::make_move_iterator(packComponents.begin()), std::make_move_iterator(packComponents.end()));
		}
		callInterfaceIfPresent(cl, pack.victor, &CGameInterface::showInfoDialog, EInfoWindowMode::MODAL, UIHelper::getArtifactsInfoWindowText(artComponents.size()),
			artComponents, soundBase::soundID(0));
	}

	for(auto & artPack : pack.movingArtifacts)
		visitBulkMoveArtifacts(artPack);

	if(pack.raisedStack.getCreature())
		callInterfaceIfPresent(cl, pack.victor, &CGameInterface::showInfoDialog, EInfoWindowMode::AUTO,
			UIHelper::getNecromancyInfoWindowText(pack.raisedStack), std::vector<Component>{Component(ComponentType::CREATURE, pack.raisedStack.getId(),
			pack.raisedStack.getCount())}, UIHelper::getNecromancyInfoWindowSound());

	callInterfaceIfPresent(cl, pack.victor, &IGameEventsReceiver::battleResultsApplied);
	callInterfaceIfPresent(cl, pack.loser, &IGameEventsReceiver::battleResultsApplied);
	callInterfaceIfPresent(cl, PlayerColor::SPECTATOR, &IGameEventsReceiver::battleResultsApplied);
}

void ApplyClientNetPackVisitor::visitBattleEnded(BattleEnded & pack)
{
	callInterfaceIfPresent(cl, pack.victor, &IGameEventsReceiver::battleEnded);
	callInterfaceIfPresent(cl, pack.loser, &IGameEventsReceiver::battleEnded);
	callInterfaceIfPresent(cl, PlayerColor::SPECTATOR, &IGameEventsReceiver::battleEnded);
}

void ApplyClientNetPackVisitor::visitBattleUnitsChanged(BattleUnitsChanged & pack)
{
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleUnitsChanged, pack.battleID, pack.changedStacks);
}

void ApplyClientNetPackVisitor::visitBattleObstaclesChanged(BattleObstaclesChanged & pack)
{
	//inform interfaces about the changed obstacle
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleObstaclesChanged, pack.battleID, pack.change);
}

void ApplyClientNetPackVisitor::visitCatapultAttack(CatapultAttack & pack)
{
	//inform interfaces about catapult attack
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::battleCatapultAttacked, pack.battleID, pack);
}

void ApplyClientNetPackVisitor::visitEndAction(EndAction & pack)
{
	if(cl.currentBattleAction)
	{
		if(const auto * battle = gs.getBattle(pack.battleID))
		{
			const PlayerColor actingPlayer = battle->getSide(cl.currentBattleAction->side).color;
			if(auto it = cl.playerint.find(actingPlayer); it != cl.playerint.end())
				if(auto provider = std::dynamic_pointer_cast<AiRouter::IBattleReasoningProvider>(it->second))
					provider->commitPendingBattleReasoning();
		}
	}
	callBattleInterfaceIfPresentForBothSides(cl, pack.battleID, &IBattleEventsReceiver::actionFinished, pack.battleID, *cl.currentBattleAction);
	cl.currentBattleAction.reset();
}

void ApplyClientNetPackVisitor::visitPackageApplied(PackageApplied & pack)
{
	callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::requestRealized, &pack);
	if(!cl.waitingRequest.tryRemovingElement(pack.requestID))
		logNetwork->warn("Surprising server message! PackageApplied for unknown requestID!");
}

void ApplyClientNetPackVisitor::visitQuestionResolved(QuestionResolved & pack)
{
	callAllInterfaces(cl, &IGameEventsReceiver::questionResolved, pack.questionID);
}

void ApplyClientNetPackVisitor::visitSystemMessage(SystemMessage & pack)
{
	// usually used to receive error messages from server
	logNetwork->error("System message: %s", pack.text.toString(&GAME->translator()));

	GAME->server().getGameChat().onNewSystemMessageReceived(pack.text.toString(&GAME->translator()));
}

void ApplyClientNetPackVisitor::visitPlayerBlocked(PlayerBlocked & pack)
{
	callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::playerBlocked, pack.reason, pack.startOrEnd == PlayerBlocked::BLOCKADE_STARTED);
}

void ApplyClientNetPackVisitor::visitPlayerStartsTurn(PlayerStartsTurn & pack)
{
	logNetwork->debug("Server gives turn to %s", pack.player.toString());

	callAllInterfaces(cl, &IGameEventsReceiver::playerStartsTurn, pack.player);
	callOnlyThatInterface(cl, pack.player, &CGameInterface::yourTurn, pack.questionID);
}

void ApplyClientNetPackVisitor::visitPlayerEndsTurn(PlayerEndsTurn & pack)
{
	logNetwork->debug("Server ends turn of %s", pack.player.toString());

	callAllInterfaces(cl, &IGameEventsReceiver::playerEndsTurn, pack.player);

	if(!settings["session"]["aiSolo"].Bool() || !GAME->interface() || GAME->interface()->playerID != pack.player)
		return;

	// the AI has finished the turn it was asked to stop after
	if(settings["session"]["aiSoloStopRequested"].Bool())
	{
		Settings session = settings.write["session"];
		session["aiSoloStopRequested"].Bool() = false;

		requestAiSoloToggle(EAiSoloMode::NONE);
		return;
	}

	// gosolo without a mode asks after every turn whether the AI shall keep playing
	if(settings["session"]["aiSoloAskEachTurn"].Bool())
	{
		GAME->interface()->showYesNoDialog(
			LIBRARY->generaltexth->translate("vcmi.adventureMap.confirmAiSoloContinue"),
			nullptr,
			requestAiSoloStop,
			{},
			aiSoloPromptTimeoutMs);
	}
}

void ApplyClientNetPackVisitor::visitTurnTimeUpdate(TurnTimeUpdate & pack)
{
	logNetwork->debug("Server sets turn timer {turn: %d, base: %d, battle: %d, creature: %d} for %s", pack.turnTimer.turnTimer, pack.turnTimer.baseTimer, pack.turnTimer.battleTimer, pack.turnTimer.unitTimer, pack.player.toString());
}

void ApplyClientNetPackVisitor::visitPlayerMessageClient(PlayerMessageClient & pack)
{
	logNetwork->debug("pack.player %s sends a message: %s", pack.player.toString(), pack.text);

	GAME->server().getGameChat().onNewGameMessageReceived(pack.player, pack.text);
}

void ApplyClientNetPackVisitor::visitAdvmapSpellCast(AdvmapSpellCast & pack)
{
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);

	auto caster = cl.gameInfo().getHero(pack.casterID);
	if(caster)
		//consider notifying other interfaces that see hero?
		callInterfaceIfPresent(cl, caster->getOwner(), &IGameEventsReceiver::advmapSpellCast, caster, pack.spellID);
	else
		logNetwork->error("Invalid hero instance");
}

void ApplyClientNetPackVisitor::visitShowWorldViewEx(ShowWorldViewEx & pack)
{
	callOnlyThatInterface(cl, pack.player, &CGameInterface::showWorldViewEx, pack.objectPositions, pack.showTerrain);
}

void ApplyClientNetPackVisitor::visitOpenWindow(OpenWindow & pack)
{
	switch(pack.window)
	{
	case EOpenWindowMode::RECRUITMENT_FIRST:
	case EOpenWindowMode::RECRUITMENT_ALL:
		{
			const CGDwelling *dw = dynamic_cast<const CGDwelling*>(cl.gameInfo().getObj(ObjectInstanceID(pack.object)));
			const CArmedInstance *dst = dynamic_cast<const CArmedInstance*>(cl.gameInfo().getObj(ObjectInstanceID(pack.visitor)));
			callInterfaceIfPresent(cl, dst->tempOwner, &IGameEventsReceiver::showRecruitmentDialog, dw, dst, pack.window == EOpenWindowMode::RECRUITMENT_FIRST ? 0 : -1, pack.questionID);
		}
		break;
	case EOpenWindowMode::SHIPYARD_WINDOW:
		{
			assert(pack.questionID == QuestionID::NONE);
			const auto * sy = dynamic_cast<const IShipyard *>(cl.gameInfo().getObj(ObjectInstanceID(pack.object)));
			callInterfaceIfPresent(cl, sy->getObject()->getOwner(), &IGameEventsReceiver::showShipyardDialog, sy);
		}
		break;
	case EOpenWindowMode::THIEVES_GUILD:
		{
			assert(pack.questionID == QuestionID::NONE);
			//displays Thieves' Guild window (when hero enters Den of Thieves)
			const CGObjectInstance *obj = cl.gameInfo().getObj(ObjectInstanceID(pack.object));
			const CGHeroInstance *hero = cl.gameInfo().getHero(ObjectInstanceID(pack.visitor));
			callInterfaceIfPresent(cl, hero->getOwner(), &IGameEventsReceiver::showThievesGuildWindow, obj);
		}
		break;
	case EOpenWindowMode::UNIVERSITY_WINDOW:
		{
			//displays University window (when hero enters University on adventure map)
			const auto * market = cl.gameState().getMarket(ObjectInstanceID(pack.object));
			const CGHeroInstance *hero = cl.gameInfo().getHero(ObjectInstanceID(pack.visitor));
			callInterfaceIfPresent(cl, hero->tempOwner, &IGameEventsReceiver::showUniversityWindow, market, hero, pack.questionID);
		}
		break;
	case EOpenWindowMode::MARKET_WINDOW:
		{
			//displays Thieves' Guild window (when hero enters Den of Thieves)
			const CGObjectInstance *obj = cl.gameInfo().getObj(ObjectInstanceID(pack.object));
			const CGHeroInstance *hero = cl.gameInfo().getHero(ObjectInstanceID(pack.visitor));
			const auto market = cl.gameState().getMarket(pack.object);
			const auto * tile = cl.gameInfo().getTile(obj->visitablePos());
			const auto * topObject = cl.gameInfo().getObjInstance(tile->visitableObjects.back());
			callInterfaceIfPresent(cl, topObject->getOwner(), &IGameEventsReceiver::showMarketWindow, market, hero, pack.questionID);
		}
		break;
	case EOpenWindowMode::HILL_FORT_WINDOW:
		{
			assert(pack.questionID == QuestionID::NONE);
			//displays Hill fort window
			const CGObjectInstance *obj = cl.gameInfo().getObj(ObjectInstanceID(pack.object));
			const CGHeroInstance *hero = cl.gameInfo().getHero(ObjectInstanceID(pack.visitor));
			const auto * tile = cl.gameInfo().getTile(obj->visitablePos());
			const auto * topObject = cl.gameInfo().getObjInstance(tile->visitableObjects.back());
			callInterfaceIfPresent(cl, topObject->getOwner(), &IGameEventsReceiver::showHillFortWindow, obj, hero);
		}
		break;
	case EOpenWindowMode::PUZZLE_MAP:
		{
			assert(pack.questionID == QuestionID::NONE);
			const CGHeroInstance *hero = cl.gameInfo().getHero(ObjectInstanceID(pack.visitor));
			callInterfaceIfPresent(cl, hero->getOwner(), &IGameEventsReceiver::showPuzzleMap);
		}
		break;
	case EOpenWindowMode::TAVERN_WINDOW:
		{
			const CGObjectInstance *obj1 = cl.gameInfo().getObj(ObjectInstanceID(pack.object));
			const CGHeroInstance * hero = cl.gameInfo().getHero(ObjectInstanceID(pack.visitor));
			callInterfaceIfPresent(cl, hero->tempOwner, &IGameEventsReceiver::showTavernWindow, obj1, hero, pack.questionID);
		}
		break;
	}
}

void ApplyClientNetPackVisitor::visitCenterView(CenterView & pack)
{
	callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::centerView, pack.pos, pack.focusTime);
}

void ApplyClientNetPackVisitor::visitNewObject(NewObject & pack)
{
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);

	const CGObjectInstance * obj = pack.newObject.get();
	GAME->map().onObjectFadeIn(obj, pack.initiator);

	for(auto i=cl.playerint.begin(); i!=cl.playerint.end(); i++)
	{
		if(gs.isVisibleFor(obj, i->first))
			i->second->newObject(obj);
	}

	GAME->map().waitForOngoingAnimations();
}

void ApplyClientNetPackVisitor::visitSetAvailableArtifacts(SetAvailableArtifacts & pack)
{
	if(!pack.id.hasValue()) //artifact merchants globally
	{
		callAllInterfaces(cl, &IGameEventsReceiver::availableArtifactsChanged, nullptr);
	}
	else
	{
		const CGBlackMarket *bm = dynamic_cast<const CGBlackMarket *>(cl.gameInfo().getObj(ObjectInstanceID(pack.id)));
		assert(bm);
		const auto * tile = cl.gameInfo().getTile(bm->visitablePos());
		// Objects without a visitable tile (e.g. some objects from mods) are never added to this list.
		// Such a market cannot be visited by anyone, so there is no player to notify.
		if(!tile || tile->visitableObjects.empty())
			return;

		const auto * topObject = cl.gameInfo().getObjInstance(tile->visitableObjects.back());

		callInterfaceIfPresent(cl, topObject->getOwner(), &IGameEventsReceiver::availableArtifactsChanged, bm);
	}
}

void ApplyClientNetPackVisitor::visitEntitiesChanged(EntitiesChanged & pack)
{
	callAllInterfaces(cl, &CGameInterface::invalidatePaths);
}

void ApplyClientNetPackVisitor::visitPlayerCheated(PlayerCheated & pack)
{
	if(pack.colorScheme != ColorScheme::KEEP && vstd::contains(cl.playerint, pack.player))
		cl.playerint[pack.player]->setColorScheme(pack.colorScheme);

	// the cheat reaches every client, only the one playing that color hands its turn over
	if(pack.aiSolo != EAiSoloMode::NONE && GAME->interface() && GAME->interface()->playerID == pack.player)
	{
		if(settings["session"]["aiSolo"].Bool())
			requestAiSoloStop();
		else
			requestAiSoloToggle(pack.aiSolo, pack.localOnlyCheat); // only a counted cheat may reveal the enemies
	}
}

void ApplyClientNetPackVisitor::visitChangeTownName(ChangeTownName & pack)
{
	if(!adventureInt)
		return;

	const CGTownInstance *town = gs.getTown(pack.tid);
	if(town)
	{
		adventureInt->onTownChanged(town);
		ENGINE->windows().totalRedraw();
	}
}

void ApplyClientNetPackVisitor::visitResponseStatistic(ResponseStatistic & pack)
{
	callInterfaceIfPresent(cl, pack.player, &IGameEventsReceiver::responseStatistic, pack.statistic);
}
