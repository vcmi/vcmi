/*
 * ExternalAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ExternalAI.h"

#include "../../lib/AsyncRunner.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/CConfigHandler.h"
#include "../../lib/CPlayerState.h"
#include "../../lib/CThreadHelper.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/entities/hero/CHero.h"
#include "../../lib/texts/MetaString.h"
#include "../../lib/UnlockGuard.h"
#include "../../lib/callback/CCallback.h"
#include "../../lib/entities/building/CBuilding.h"
#include "../../lib/entities/faction/CTown.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/gameState/EVictoryLossCheckResult.h"
#include "../../lib/json/JsonNode.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapping/TerrainTile.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/networkPacks/PacksForClientBattle.h"
#include "../../lib/networkPacks/PacksForServer.h"
#include "../../lib/pathfinder/CGPathNode.h"
#include "../../lib/pathfinder/PathfinderCache.h"
#include "../../lib/pathfinder/PathfinderOptions.h"
#include "../../lib/serializer/CTypeList.h"
#include "../../lib/CStack.h"
#include "../../lib/battle/BattleAction.h"
#include "../../lib/battle/CPlayerBattleCallback.h"
#include "../../lib/battle/Destination.h"
#include "../../lib/callback/CBattleCallback.h"
#include "../../lib/mapObjects/CGDwelling.h"
#include "../../lib/mapObjects/IObjectInterface.h"
#include "../../lib/networkPacks/Component.h"
#include "../../lib/spells/CSpellHandler.h"
#include "../../lib/spells/ISpellMechanics.h"
#include "../../lib/spells/Problem.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
constexpr int PROTOCOL_VERSION = 2;

JsonNode tileToJson(const int3 & tile)
{
	JsonNode result;
	result.Vector().emplace_back(static_cast<int32_t>(tile.x));
	result.Vector().emplace_back(static_cast<int32_t>(tile.y));
	result.Vector().emplace_back(static_cast<int32_t>(tile.z));
	return result;
}

JsonNode resourcesToJson(const ResourceSet & resources)
{
	JsonNode result;
	result.Struct(); // keep "{}" for an empty set
	for(const auto & [resource, amount] : resources)
		result[GameResID::encode(resource.getNum())].Integer() = amount;
	return result;
}

JsonNode armyToJson(const CCreatureSet & army)
{
	JsonNode result;
	result.Vector();
	for(const auto & [slot, stack] : army.Slots())
	{
		if(!stack->getType())
			continue;
		JsonNode entry;
		entry["slot"].Integer() = slot.getNum();
		entry["creature"].String() = stack->getCreature()->getJsonKey();
		entry["creature_id"].Integer() = stack->getCreature()->getId().getNum();
		entry["count"].Integer() = stack->getCount();
		result.Vector().push_back(entry);
	}
	return result;
}

JsonNode okResult()
{
	JsonNode result;
	result["ok"].Bool() = true;
	return result;
}

JsonNode errorResult(const std::string & message)
{
	JsonNode result;
	result["ok"].Bool() = false;
	result["error"].String() = message;
	return result;
}
}

ExternalAI::ExternalAI() = default;

ExternalAI::~ExternalAI()
{
	finish();
	if(sock >= 0)
		::close(sock);
}

std::string ExternalAI::getBattleAIName() const
{
	if(settings["ai"]["combatEnemyAI"].getType() == JsonNode::JsonType::DATA_STRING)
		return settings["ai"]["combatEnemyAI"].String();
	return "BattleAI";
}

// ---------------------------------------------------------------------------
// Connection

void ExternalAI::connectToController()
{
	const char * portEnv = std::getenv("VCMI_EXTERNAL_AI_PORT");
	int port = portEnv ? std::atoi(portEnv) : 7777;

	sock = ::socket(AF_INET, SOCK_STREAM, 0);
	if(sock < 0)
		throw std::runtime_error("ExternalAI: cannot create socket");

	sockaddr_in addr{};
	addr.sin_family = AF_INET;
	addr.sin_port = htons(static_cast<uint16_t>(port));
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

	// The controller may still be starting; retry for up to ~10 s
	for(int attempt = 0;; ++attempt)
	{
		if(::connect(sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0)
			break;
		if(attempt >= 100)
			throw std::runtime_error("ExternalAI: cannot connect to controller on port " + std::to_string(port));
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}

	int flag = 1;
	::setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &flag, sizeof(flag));
	logAi->info("ExternalAI: player %s connected to controller on port %d", playerID.toString(), port);
}

void ExternalAI::sendMessage(const JsonNode & message)
{
	std::lock_guard lock(sendMutex);
	if(sock < 0)
		return;

	// JsonWriter's "compact" mode still breaks lines; raw newlines only occur between tokens
	// (newlines inside strings are escaped), so flattening keeps the JSON valid.
	std::string line = message.toString();
	std::replace(line.begin(), line.end(), '\n', ' ');
	std::replace(line.begin(), line.end(), '\t', ' ');
	line += "\n";
	size_t sent = 0;
	while(sent < line.size())
	{
		ssize_t n = ::send(sock, line.data() + sent, line.size() - sent, 0);
		if(n <= 0)
		{
			logAi->error("ExternalAI: lost connection to controller while sending");
			::close(sock);
			sock = -1;
			return;
		}
		sent += n;
	}
}

JsonNode ExternalAI::receiveMessage()
{
	while(true)
	{
		auto newline = readBuffer.find('\n');
		if(newline != std::string::npos)
		{
			std::string line = readBuffer.substr(0, newline);
			readBuffer.erase(0, newline + 1);
			if(line.empty())
				continue;
			return JsonNode(line.data(), line.size(), "externalAI");
		}

		if(sock < 0)
			return JsonNode();

		char chunk[4096];
		ssize_t n = ::recv(sock, chunk, sizeof(chunk), 0);
		if(n <= 0)
		{
			logAi->error("ExternalAI: controller closed the connection");
			::close(sock);
			sock = -1;
			return JsonNode();
		}
		readBuffer.append(chunk, n);
	}
}

JsonNode ExternalAI::exchange(const JsonNode & message)
{
	std::lock_guard lock(conversationMutex);
	sendMessage(message);
	return receiveMessage();
}

// ---------------------------------------------------------------------------
// Status tracking (mirrors the parts of Nullkiller2's AIStatus we need)

void ExternalAI::addQuestion(QuestionID questionID)
{
	if(questionID == QuestionID(-1))
		return;
	std::lock_guard lock(mx);
	pendingQuestions.insert(questionID);
}

void ExternalAI::answerAsync(QuestionID questionID, int selection)
{
	if(!asyncTasks)
		return;
	asyncTasks->run([this, questionID, selection]()
	{
		ScopedThreadName guard("ExternalAI::answer");
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			if(questionID != QuestionID(-1))
				cc->selectionMade(selection, questionID);
		}
		catch(const std::exception & e)
		{
			logAi->debug("ExternalAI: answer not sent: %s", e.what());
		}
	});
}

void ExternalAI::askQuestion(QuestionID questionID, JsonNode question, int defaultValue, std::function<void(const JsonNode &)> beforeAnswer)
{
	addQuestion(questionID);
	if(!asyncTasks)
		return;

	question["type"].String() = "question";
	question["default"].Integer() = defaultValue;

	asyncTasks->run([this, questionID, question, defaultValue, beforeAnswer]()
	{
		ScopedThreadName guard("ExternalAI::question");
		std::shared_lock gsLock(CGameState::mutex);

		int answer = defaultValue;
		JsonNode reply;
		if(externalDialogs)
		{
			auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
			reply = exchange(question);
		}
		if(reply["value"].isNumber())
		{
			int value = static_cast<int>(reply["value"].Integer());
			for(const auto & choice : question["choices"].Vector())
				if(choice["value"].Integer() == value)
					answer = value;
			if(answer != value)
				logAi->warn("ExternalAI: answer %d is not a valid choice for %s, using %d", value, question["kind"].String(), answer);
		}

		try
		{
			if(beforeAnswer)
				beforeAnswer(reply);

			if(questionID != QuestionID(-1))
				cc->selectionMade(answer, questionID);
		}
		catch(const std::exception & e)
		{
			logAi->debug("ExternalAI: answer not sent: %s", e.what());
		}
	});
}

void ExternalAI::waitTillFree()
{
	auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
	std::unique_lock lock(mx);
	cv.wait(lock, [this]()
	{
		return gameEnded || (!battleOngoing && !heroMoving && visitsInProgress == 0 && pendingQuestions.empty());
	});
}

void ExternalAI::requestSent(const CPackForServer * pack, int requestID)
{
	if(auto answer = dynamic_cast<const QuestionAnswer *>(pack))
	{
		std::lock_guard lock(mx);
		answerRequests[requestID] = answer->questionID;
	}
}

void ExternalAI::requestRealized(PackageApplied * pa)
{
	std::lock_guard lock(mx);
	if(pa->packType == CTypeList::getInstance().getTypeID<EndTurn>(nullptr) && pa->result)
		havingTurn = false;

	if(pa->packType == CTypeList::getInstance().getTypeID<QuestionAnswer>(nullptr))
	{
		auto it = answerRequests.find(pa->requestID);
		if(it != answerRequests.end())
		{
			if(pa->result)
				pendingQuestions.erase(it->second);
			else
				logAi->error("ExternalAI: server rejected answer to question %d", it->second.getNum());
			answerRequests.erase(it);
		}
	}
	cv.notify_all();
}

void ExternalAI::playerBlocked(int reason, bool start)
{
	std::lock_guard lock(mx);
	if(start && reason == PlayerBlocked::UPCOMING_BATTLE)
		battleOngoing = true;
	if(reason == PlayerBlocked::ONGOING_MOVEMENT)
		heroMoving = start;
	cv.notify_all();
}

void ExternalAI::heroVisit(const CGHeroInstance * visitor, const CGObjectInstance * visitedObj, bool start)
{
	std::lock_guard lock(mx);
	visitsInProgress += start ? 1 : -1;
	vstd::amax(visitsInProgress, 0);
	cv.notify_all();
}

void ExternalAI::battleStart(const BattleID & battleID, const CCreatureSet * army1, const CCreatureSet * army2, int3 tile, const CGHeroInstance * hero1, const CGHeroInstance * hero2, BattleSide side, bool replayAllowed)
{
	{
		std::lock_guard lock(mx);
		battleOngoing = true;
	}
	CAdventureAI::battleStart(battleID, army1, army2, tile, hero1, hero2, side, replayAllowed);
}

void ExternalAI::battleEnd(const BattleID & battleID, const BattleResult * br, QuestionID questionID)
{
	if(externalBattles)
	{
		JsonNode message;
		message["type"].String() = "battle_end";
		message["battle_id"].Integer() = battleID.getNum();
		auto battle = cbc->getBattle(battleID);
		message["won"].Bool() = battle && br->winner == battle->battleGetMySide();
		sendMessage(message);
	}
	lastBattleResult = JsonNode();
	CAdventureAI::battleEnd(battleID, br, questionID);
}

void ExternalAI::battleEnded()
{
	std::lock_guard lock(mx);
	battleOngoing = false;
	cv.notify_all();
}

void ExternalAI::gameOver(PlayerColor player, const EVictoryLossCheckResult & victoryLossCheckResult)
{
	JsonNode message;
	message["type"].String() = "game_over";
	message["player"].String() = player.toString();
	message["victory"].Bool() = victoryLossCheckResult.victory();
	message["me"].Bool() = player == playerID;
	message["day"].Integer() = cc->getCalendar().getCurrentDay();
	sendMessage(message);

	if(player == playerID)
	{
		std::lock_guard lock(mx);
		gameEnded = true;
		cv.notify_all();
	}
}

// ---------------------------------------------------------------------------
// Lifecycle

void ExternalAI::initGameInterface(std::shared_ptr<Environment> ENV, std::shared_ptr<CCallback> callback)
{
	env = ENV;
	cbc = callback;
	cc = callback;
	playerID = cc->getPlayerID().value();
	cc->waitTillRealize = true;

	asyncTasks = std::make_unique<AsyncRunner>();
	pathfinderCache = std::make_unique<PathfinderCache>(cc.get(), PathfinderOptions(*cc));

	connectToController();

	JsonNode hello;
	hello["type"].String() = "hello";
	hello["protocol"].Integer() = PROTOCOL_VERSION;
	hello["player"].String() = playerID.toString();
	int3 mapSize = cc->getMapSize();
	hello["map_size"] = tileToJson(mapSize);

	// The controller answers with what it wants to decide itself
	JsonNode config = exchange(hello);
	externalBattles = config["battles"].String() == "external";
	externalDialogs = config["dialogs"].String() == "external";
	logAi->info("ExternalAI: battles %s, dialogs %s", externalBattles ? "external" : "auto", externalDialogs ? "external" : "auto");
}

void ExternalAI::finish()
{
	{
		std::lock_guard lock(mx);
		gameEnded = true;
		cv.notify_all();
	}
	if(sock >= 0)
		::shutdown(sock, SHUT_RDWR); // unblock a pending recv
	if(asyncTasks)
	{
		asyncTasks->wait();
		asyncTasks.reset();
	}
}

void ExternalAI::yourTurn(QuestionID questionID)
{
	{
		std::lock_guard lock(mx);
		havingTurn = true;
	}
	addQuestion(questionID);
	answerAsync(questionID, 0);

	asyncTasks->run([this]()
	{
		ScopedThreadName guard("ExternalAI::turn");
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			playTurn();
		}
		catch(const std::exception & e)
		{
			logAi->error("ExternalAI: turn aborted: %s", e.what());
		}
	});
}

void ExternalAI::playTurn()
{
	waitTillFree();
	logAi->info("ExternalAI: player %s starting turn, day %d", playerID.toString(), cc->getCalendar().getCurrentDay());

	JsonNode lastResult;
	int actions = 0;
	while(true)
	{
		{
			std::lock_guard lock(mx);
			if(gameEnded)
				return;
		}

		pathfinderCache->invalidatePaths();
		JsonNode state = describeState(lastResult);

		JsonNode action;
		{
			// Let the game state change while the controller thinks
			auto unlock = vstd::makeUnlockSharedGuard(CGameState::mutex);
			action = exchange(state);
		}

		if(action.isNull())
		{
			logAi->error("ExternalAI: no controller, ending turn");
			break;
		}

		bool endTurn = false;
		try
		{
			lastResult = executeAction(action, endTurn);
		}
		catch(const std::exception & e)
		{
			lastResult = errorResult(e.what());
		}
		lastResult["action"] = action;
		++actions;

		if(endTurn)
			break;
		if(actions > 500)
		{
			logAi->warn("ExternalAI: action limit reached, ending turn");
			break;
		}
	}

	finishTurn();
}

void ExternalAI::finishTurn()
{
	waitTillFree();
	if(cc->getPlayerStatus(playerID) != EPlayerStatus::INGAME)
		return;

	for(int attempt = 0; attempt < 10; ++attempt)
	{
		cc->endTurn();
		std::lock_guard lock(mx);
		if(!havingTurn || gameEnded)
			break;
	}
}

// ---------------------------------------------------------------------------
// State description

JsonNode ExternalAI::describeHero(const CGHeroInstance * hero)
{
	JsonNode result;
	result["id"].Integer() = hero->id.getNum();
	result["name"].String() = hero->getHeroType()->getNameTranslated();
	result["type"].String() = hero->getHeroType()->getJsonKey();
	result["pos"] = tileToJson(hero->visitablePos());
	result["movement"].Integer() = hero->movementPointsRemaining();
	result["mana"].Integer() = hero->mana;
	result["level"].Integer() = hero->level;
	result["experience"].Integer() = hero->exp;
	result["army"] = armyToJson(*hero);
	result["in_town"].Integer() = hero->getVisitedTown() ? hero->getVisitedTown()->id.getNum() : -1;
	result["in_boat"].Bool() = hero->inBoat();
	return result;
}

JsonNode ExternalAI::describeTown(const CGTownInstance * town)
{
	JsonNode result;
	result["id"].Integer() = town->id.getNum();
	result["name"].String() = town->getObjectName().toString(LIBRARY->staticTexts());
	result["faction"].String() = town->getFaction()->getJsonKey();
	result["pos"] = tileToJson(town->visitablePos());
	result["built_today"].Bool() = town->built >= cc->getSettings().getInteger(EGameSettings::TOWNS_BUILDINGS_PER_TURN_CAP);
	result["visiting_hero"].Integer() = town->getVisitingHero() ? town->getVisitingHero()->id.getNum() : -1;
	result["has_shipyard"].Bool() = town->hasBuilt(BuildingID::SHIPYARD);
	result["garrison"] = armyToJson(*town);

	result["built"].Vector();
	for(const auto & buildingID : town->getBuildings())
	{
		auto it = town->getTown()->buildings.find(buildingID);
		if(it != town->getTown()->buildings.end())
			result["built"].Vector().emplace_back(it->second->getJsonKey());
	}

	result["can_build"].Vector();
	for(const auto & [buildingID, building] : town->getTown()->buildings)
	{
		if(town->hasBuilt(buildingID))
			continue;
		if(cc->canBuildStructure(town, buildingID) != EBuildingState::ALLOWED)
			continue;
		JsonNode entry;
		entry["id"].Integer() = buildingID.getNum();
		entry["name"].String() = building->getJsonKey();
		entry["cost"] = resourcesToJson(building->resources);
		result["can_build"].Vector().push_back(entry);
	}

	result["recruit"].Vector();
	for(size_t level = 0; level < town->creatures.size(); ++level)
	{
		const auto & [available, creatureIDs] = town->creatures[level];
		if(creatureIDs.empty())
			continue;
		for(const auto & creatureID : creatureIDs)
		{
			const auto * creature = creatureID.toCreature();
			JsonNode entry;
			entry["level"].Integer() = static_cast<int64_t>(level);
			entry["creature"].String() = creature->getJsonKey();
			entry["creature_id"].Integer() = creatureID.getNum();
			entry["available"].Integer() = available;
			entry["cost"] = resourcesToJson(creature->getFullRecruitCost());
			result["recruit"].Vector().push_back(entry);
		}
	}
	return result;
}

JsonNode ExternalAI::describeState(const JsonNode & lastResult)
{
	JsonNode state;
	state["type"].String() = "state";
	state["player"].String() = playerID.toString();
	state["day"].Integer() = cc->getCalendar().getCurrentDay();
	state["resources"] = resourcesToJson(cc->getResourceAmount());
	if(!lastResult.isNull())
		state["last_result"] = lastResult;

	auto heroes = cc->getHeroesInfo();
	state["heroes"].Vector();
	for(const auto * hero : heroes)
		state["heroes"].Vector().push_back(describeHero(hero));

	state["towns"].Vector();
	for(const auto * town : cc->getTownsInfo())
		state["towns"].Vector().push_back(describeTown(town));

	// Paths are computed once per hero and reused for every object below
	std::vector<std::pair<const CGHeroInstance *, std::shared_ptr<const CPathsInfo>>> heroPaths;
	for(const auto * hero : heroes)
		heroPaths.emplace_back(hero, pathfinderCache->getPathsInfo(hero));

	// Exploration hints: cheapest tiles each hero can reach (today or tomorrow) that border unexplored fog
	int3 mapDims = cc->getMapSize();
	for(size_t i = 0; i < heroPaths.size(); ++i)
	{
		const auto & [hero, paths] = heroPaths[i];
		std::vector<std::pair<float, int3>> candidates;
		for(int z = 0; z < mapDims.z; ++z)
		for(int x = 0; x < mapDims.x; ++x)
		for(int y = 0; y < mapDims.y; ++y)
		{
			int3 tile(x, y, z);
			const CGPathNode * node = paths->getPathInfo(tile);
			if(!node || !node->reachable() || node->turns > 1 || tile == hero->visitablePos())
				continue;
			if(node->accessible != EPathAccessibility::ACCESSIBLE)
				continue;
			int hidden = 0;
			for(int dx = -1; dx <= 1; ++dx)
			for(int dy = -1; dy <= 1; ++dy)
			{
				int3 n(x + dx, y + dy, z);
				if(cc->isInTheMap(n) && !cc->isVisible(n))
					++hidden;
			}
			if(hidden > 0)
				candidates.emplace_back(node->cost, tile);
		}
		std::sort(candidates.begin(), candidates.end(), [](const auto & a, const auto & b){ return a.first < b.first; });
		JsonNode frontier;
		frontier.Vector();
		for(size_t c = 0; c < candidates.size() && c < 5; ++c)
		{
			JsonNode entry;
			entry["pos"] = tileToJson(candidates[c].second);
			entry["cost"].Float() = candidates[c].first;
			entry["turns"].Integer() = paths->getPathInfo(candidates[c].second)->turns;
			frontier.Vector().push_back(entry);
		}
		state["heroes"].Vector()[i]["frontier"] = frontier;
	}

	// Every visible visitable object, with how far each of our heroes is from it
	state["objects"].Vector();
	std::set<ObjectInstanceID> seen;
	int3 mapSize = cc->getMapSize();
	for(int z = 0; z < mapSize.z; ++z)
	for(int x = 0; x < mapSize.x; ++x)
	for(int y = 0; y < mapSize.y; ++y)
	{
		int3 tile(x, y, z);
		if(!cc->isVisible(tile))
			continue;
		for(const auto * obj : cc->getVisitableObjs(tile))
		{
			if(!obj || !seen.insert(obj->id).second)
				continue;
			if(obj->visitablePos() != tile)
				continue;

			JsonNode entry;
			entry["id"].Integer() = obj->id.getNum();
			entry["type"].String() = obj->getTypeName();
			entry["subtype"].String() = obj->getSubtypeName();
			entry["pos"] = tileToJson(tile);
			entry["owner"].String() = obj->getOwner().isValidPlayer() ? obj->getOwner().toString() : "neutral";

			JsonNode reach;
			reach.Struct();
			for(const auto & [hero, paths] : heroPaths)
			{
				const CGPathNode * node = paths->getPathInfo(tile);
				if(!node || !node->reachable() || hero->visitablePos() == tile)
					continue;
				JsonNode heroReach;
				heroReach["turns"].Integer() = node->turns;
				heroReach["cost"].Float() = node->cost;
				reach[std::to_string(hero->id.getNum())] = heroReach;
			}
			entry["reach"] = reach;
			state["objects"].Vector().push_back(entry);
		}
	}

	return state;
}

// ---------------------------------------------------------------------------
// Actions

JsonNode ExternalAI::executeAction(const JsonNode & action, bool & endTurn)
{
	const std::string & type = action["type"].String();

	if(type == "end_turn")
	{
		endTurn = true;
		return okResult();
	}

	if(type == "move")
	{
		const auto * hero = cc->getHero(ObjectInstanceID(static_cast<int32_t>(action["hero"].Integer())));
		if(!hero || hero->getOwner() != playerID)
			return errorResult("no such hero");
		const auto & to = action["to"].Vector();
		if(to.size() != 3)
			return errorResult("'to' must be [x, y, z]");
		int3 destination(to[0].Integer(), to[1].Integer(), to[2].Integer());
		return moveHero(hero, destination);
	}

	if(type == "build")
	{
		const auto * town = cc->getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		if(!town || town->getOwner() != playerID)
			return errorResult("no such town");
		BuildingID building(static_cast<int32_t>(action["building"].Integer()));
		if(cc->canBuildStructure(town, building) != EBuildingState::ALLOWED)
			return errorResult("cannot build that now");
		if(!cc->buildBuilding(town, building))
			return errorResult("build request failed");
		return okResult();
	}

	if(type == "recruit")
	{
		const auto * town = cc->getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		if(!town || town->getOwner() != playerID)
			return errorResult("no such town");
		CreatureID creature(static_cast<int32_t>(action["creature"].Integer()));
		int amount = static_cast<int>(action["amount"].Integer());

		int level = -1;
		int available = 0;
		for(size_t i = 0; i < town->creatures.size(); ++i)
		{
			if(vstd::contains(town->creatures[i].second, creature))
			{
				level = static_cast<int>(i);
				available = town->creatures[i].first;
			}
		}
		if(level < 0)
			return errorResult("creature not recruitable in this town");

		vstd::amin(amount, available);
		vstd::amin(amount, cc->getResourceAmount().affordableCount(creature.toCreature()->getFullRecruitCost()));
		if(amount <= 0)
			return errorResult("nothing affordable to recruit");

		const CArmedInstance * recruiter = town->getUpperArmy();
		if(!recruiter->getSlotFor(creature).validSlot())
			return errorResult("no free army slot");

		cc->recruitCreatures(town, recruiter, creature, amount, level);
		auto result = okResult();
		result["amount"].Integer() = amount;
		return result;
	}

	if(type == "transfer_army")
	{
		// Move every garrison stack of a town into the hero standing in it
		const auto * town = cc->getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		const auto * hero = cc->getHero(ObjectInstanceID(static_cast<int32_t>(action["hero"].Integer())));
		if(!town || town->getOwner() != playerID || !hero || hero->getOwner() != playerID)
			return errorResult("no such town or hero");
		if(town->getVisitingHero() != hero && town->getGarrisonHero() != hero)
			return errorResult("hero is not in that town");
		if(town->getGarrisonHero() == hero)
			return errorResult("hero is garrisoned; its army is already the town's");

		std::vector<std::pair<SlotID, const CCreature *>> stacks;
		for(const auto & [slot, stack] : town->Slots())
			if(stack->getType())
				stacks.emplace_back(slot, stack->getCreature());

		int moved = 0;
		for(const auto & [slot, creature] : stacks)
		{
			SlotID destination = hero->getSlotFor(creature);
			if(!destination.validSlot())
				continue;
			cc->mergeOrSwapStacks(town, hero, slot, destination);
			++moved;
		}
		auto result = okResult();
		result["stacks_moved"].Integer() = moved;
		return result;
	}

	if(type == "build_boat")
	{
		// object: one of our towns with a shipyard, or a shipyard we own
		const auto * object = cc->tryGetObj(ObjectInstanceID(static_cast<int32_t>(action["object"].Integer())));
		if(!object || object->getOwner() != playerID)
			return errorResult("no such object of ours");
		const auto * shipyard = dynamic_cast<const IShipyard *>(object);
		if(!shipyard)
			return errorResult("object cannot build boats");
		if(const auto * town = dynamic_cast<const CGTownInstance *>(object))
			if(!town->hasBuilt(BuildingID::SHIPYARD))
				return errorResult("town has no shipyard");
		if(shipyard->shipyardStatus() != IBoatGenerator::GOOD)
			return errorResult("boat cannot be built here now (already built, blocked or no water)");
		ResourceSet cost;
		shipyard->getBoatCost(cost);
		if(!cc->getResourceAmount().canAfford(cost))
			return errorResult("cannot afford a boat");
		cc->buildBoat(shipyard);
		return okResult();
	}

	if(type == "recruit_hero")
	{
		const auto * town = cc->getTown(ObjectInstanceID(static_cast<int32_t>(action["town"].Integer())));
		if(!town || town->getOwner() != playerID)
			return errorResult("no such town");
		auto available = cc->getAvailableHeroes(town);
		if(available.empty())
			return errorResult("no heroes in tavern");
		const CGHeroInstance * chosen = available.front();
		if(action["hero_index"].isNumber())
		{
			auto index = static_cast<size_t>(action["hero_index"].Integer());
			if(index >= available.size())
				return errorResult("hero_index out of range");
			chosen = available[index];
		}
		cc->recruitHero(town, chosen);
		return okResult();
	}

	return errorResult("unknown action type '" + type + "'");
}

JsonNode ExternalAI::moveHero(const CGHeroInstance * hero, const int3 & destination)
{
	waitTillFree();
	const ObjectInstanceID heroID = hero->id;
	const int3 start = hero->visitablePos();

	auto heroStillOurs = [&]() -> const CGHeroInstance *
	{
		const auto * h = cc->getHero(heroID);
		return h && h->getOwner() == playerID ? h : nullptr;
	};

	if(start == destination)
	{
		cc->moveHero(hero, hero->convertFromVisitablePos(destination), false);
		waitTillFree();
		return okResult();
	}

	CGPath path;
	pathfinderCache->invalidatePaths();
	if(!pathfinderCache->getPathsInfo(hero)->getPath(path, destination) || path.nodes.empty())
		return errorResult("no path");

	// path.nodes runs from the destination (index 0) back to the hero (last index)
	int steps = 0;
	for(int i = static_cast<int>(path.nodes.size()) - 1; i > 0; --i)
	{
		const CGPathNode & current = path.nodes[i];
		const CGPathNode & next = path.nodes[i - 1];

		hero = heroStillOurs();
		if(!hero)
			break;
		if(hero->visitablePos() != current.coord)
			break; // something on the way stopped us
		if(next.turns > 0)
			break; // out of movement points for today
		if(next.isTeleportAction())
		{
			// The hero stands on the entrance; entering it opens the exit dialog, which picks this exit
			{
				std::lock_guard lock(mx);
				plannedTeleportExit = next.coord;
			}
			cc->moveHero(hero, hero->pos, false);
			waitTillFree();
			{
				std::lock_guard lock(mx);
				plannedTeleportExit = int3(-1);
			}
			++steps;
			continue;
		}

		// Air needs transit; so does stepping onto a teleport we are about to enter on the next step,
		// so the hero waits on it instead of visiting it (and picking an exit) right away
		bool transit = next.layer == EPathfindingLayer::AIR || (i >= 2 && path.nodes[i - 2].isTeleportAction());
		cc->moveHero(hero, hero->convertFromVisitablePos(next.coord), transit, next.layer);
		waitTillFree();
		++steps;
	}

	auto result = okResult();
	result["steps"].Integer() = steps;
	hero = heroStillOurs();
	result["hero_alive"].Bool() = hero != nullptr;
	if(hero)
	{
		result["pos"] = tileToJson(hero->visitablePos());
		result["arrived"].Bool() = hero->visitablePos() == destination;
	}
	return result;
}

// ---------------------------------------------------------------------------
// Battles: one message per unit turn when the controller handles battles

namespace
{
const char * sideName(BattleSide side)
{
	return side == BattleSide::LEFT_SIDE ? "left" : "right";
}
}

void ExternalAI::activeStack(const BattleID & battleID, const CStack * stack)
{
	auto battle = cbc->getBattle(battleID);
	const bool siegeHelper = stack->isCatapult() || (stack->hasBonusOfType(BonusType::SIEGE_WEAPON) && stack->hasBonusOfType(BonusType::HEALER));
	if(!externalBattles || !battle || battle->battleGetTacticDist() > 0 || siegeHelper)
	{
		CAdventureAI::activeStack(battleID, stack);
		return;
	}
	playBattleTurn(battleID, stack);
}

void ExternalAI::playBattleTurn(const BattleID & battleID, const CStack * stack)
{
	auto battle = cbc->getBattle(battleID);
	const BattleSide mySide = battle->battleGetMySide();

	JsonNode message;
	message["type"].String() = "battle";
	message["battle_id"].Integer() = battleID.getNum();
	message["my_side"].String() = sideName(mySide);
	message["active"].Integer() = stack->unitId();
	if(!lastBattleResult.isNull())
		message["last_result"] = lastBattleResult;
	lastBattleResult = JsonNode();

	// Units on the battlefield
	std::vector<const CStack *> enemies;
	message["units"].Vector();
	for(const auto * unit : battle->battleGetAllStacks())
	{
		if(!unit->alive() || unit->isGhost())
			continue;
		JsonNode entry;
		entry["id"].Integer() = unit->unitId();
		entry["creature"].String() = unit->unitType()->getJsonKey();
		entry["side"].String() = sideName(unit->unitSide());
		entry["mine"].Bool() = unit->unitSide() == mySide;
		entry["count"].Integer() = unit->getCount();
		entry["first_hp_left"].Integer() = unit->getFirstHPleft();
		entry["total_health"].Integer() = unit->getTotalHealth();
		entry["pos"].Integer() = unit->getPosition().toInt();
		entry["double_wide"].Bool() = unit->doubleWide();
		entry["shooter"].Bool() = unit->isShooter();
		entry["speed"].Integer() = unit->getMovementRange();
		entry["attack"].Integer() = unit->getAttack(false);
		entry["defense"].Integer() = unit->getDefense(false);
		entry["min_damage"].Integer() = unit->getMinDamage(false);
		entry["max_damage"].Integer() = unit->getMaxDamage(false);
		entry["waited"].Bool() = unit->waited();
		entry["turret"].Bool() = unit->isTurret();
		message["units"].Vector().push_back(entry);
		if(unit->unitSide() != mySide && unit->isValidTarget())
			enemies.push_back(unit);
	}

	// What the active unit can do; the reply is checked against these before it is sent
	BattleHexArray reachable = battle->battleGetAvailableHexes(stack, true);
	BattleHexArray standable = reachable;
	standable.insert(stack->getPosition());

	std::set<int> moves;
	message["moves"].Vector();
	for(const auto & hex : reachable)
	{
		if(hex == stack->getPosition())
			continue;
		moves.insert(hex.toInt());
		message["moves"].Vector().emplace_back(static_cast<int32_t>(hex.toInt()));
	}

	std::set<std::pair<uint32_t, int>> melee;
	message["melee"].Vector();
	for(const auto * enemy : enemies)
	{
		if(!battle->battleCanAttackUnit(stack, enemy))
			continue;
		for(const auto & from : standable)
		{
			bool canAttack = false;
			for(const auto & targetHex : enemy->getHexes())
				if(battle->battleCanAttackFromHex(standable, stack, targetHex, from))
					canAttack = true;
			if(!canAttack || !melee.emplace(enemy->unitId(), from.toInt()).second)
				continue;
			JsonNode entry;
			entry["target"].Integer() = enemy->unitId();
			entry["from"].Integer() = from.toInt();
			message["melee"].Vector().push_back(entry);
		}
	}

	std::set<uint32_t> ranged;
	message["ranged"].Vector();
	if(battle->battleCanShoot(stack))
	{
		for(const auto * enemy : enemies)
		{
			if(!battle->battleCanShoot(stack, enemy->getPosition()))
				continue;
			ranged.insert(enemy->unitId());
			message["ranged"].Vector().emplace_back(static_cast<int64_t>(enemy->unitId()));
		}
	}

	const bool canWait = !stack->waited();
	const bool canRetreat = battle->battleCanFlee();
	message["can_wait"].Bool() = canWait;
	message["can_retreat"].Bool() = canRetreat;

	// Hero spells that can be cast now, with the unit hexes each one can target
	std::map<int, std::set<int>> spellTargets;
	message["spells"].Vector();
	const CGHeroInstance * hero = battle->battleGetMyHero();
	if(hero)
	{
		message["hero_mana"].Integer() = hero->mana;
		if(battle->battleCanCastSpell(hero, spells::Mode::HERO) == ESpellCastProblem::OK)
		{
			for(const auto * spell : LIBRARY->spellh->getObjects())
			{
				if(!spell->isCombat() || !spell->canBeCast(battle.get(), spells::Mode::HERO, hero))
					continue;
				spells::BattleCast cast(battle.get(), hero, spells::Mode::HERO, spell);
				auto mechanics = spell->battleMechanics(&cast);
				JsonNode entry;
				entry["id"].Integer() = spell->getIndex();
				entry["name"].String() = spell->getJsonKey();
				entry["cost"].Integer() = battle->battleGetSpellCost(spell, hero);
				entry["targets"].Vector();
				for(const auto * unit : battle->battleGetAllStacks())
				{
					if(!unit->alive() || unit->isGhost())
						continue;
					spells::detail::ProblemImpl problem;
					battle::Target target = {battle::Destination(unit->getPosition())};
					if(!mechanics->canBeCastAt(target, problem))
						continue;
					if(spellTargets[spell->getIndex()].insert(unit->getPosition().toInt()).second)
					{
						JsonNode t;
						t["hex"].Integer() = unit->getPosition().toInt();
						t["unit"].Integer() = unit->unitId();
						entry["targets"].Vector().push_back(t);
					}
				}
				if(!entry["targets"].Vector().empty())
					message["spells"].Vector().push_back(entry);
			}
		}
	}

	JsonNode reply = exchange(message);
	const std::string type = reply["type"].String();
	auto battleNow = cbc->getBattle(battleID);
	if(!battleNow)
		return;

	auto fallback = [&](const std::string & why)
	{
		lastBattleResult["ok"].Bool() = false;
		lastBattleResult["error"].String() = why;
		lastBattleResult["action"] = reply;
		CAdventureAI::activeStack(battleID, stack);
	};
	auto accept = [&]()
	{
		lastBattleResult["ok"].Bool() = true;
		lastBattleResult["action"] = reply;
	};

	if(type == "move")
	{
		int hex = static_cast<int>(reply["hex"].Integer());
		if(!moves.count(hex))
			return fallback("hex is not reachable");
		accept();
		cbc->battleMakeUnitAction(battleID, BattleAction::makeMove(stack, BattleHex(hex)));
	}
	else if(type == "melee")
	{
		auto targetID = static_cast<uint32_t>(reply["target"].Integer());
		int from = static_cast<int>(reply["from"].Integer());
		const auto * target = battleNow->battleGetUnitByID(targetID);
		if(!target || !melee.count({targetID, from}))
			return fallback("not a listed melee option");
		accept();
		cbc->battleMakeUnitAction(battleID, BattleAction::makeMeleeAttack(stack, target, BattleHex(from)));
	}
	else if(type == "shoot")
	{
		auto targetID = static_cast<uint32_t>(reply["target"].Integer());
		const auto * target = battleNow->battleGetUnitByID(targetID);
		if(!target || !ranged.count(targetID))
			return fallback("cannot shoot that target");
		accept();
		cbc->battleMakeUnitAction(battleID, BattleAction::makeRangedAttack(stack, target));
	}
	else if(type == "wait")
	{
		if(!canWait)
			return fallback("unit already waited");
		accept();
		cbc->battleMakeUnitAction(battleID, BattleAction::makeWait(stack));
	}
	else if(type == "defend")
	{
		accept();
		cbc->battleMakeUnitAction(battleID, BattleAction::makeDefend(stack));
	}
	else if(type == "retreat")
	{
		if(!canRetreat)
			return fallback("cannot retreat");
		accept();
		cbc->battleMakeUnitAction(battleID, BattleAction::makeRetreat(mySide));
	}
	else if(type == "cast")
	{
		int spellID = static_cast<int>(reply["spell"].Integer());
		int hex = static_cast<int>(reply["target_hex"].Integer());
		auto it = spellTargets.find(spellID);
		if(it == spellTargets.end() || !it->second.count(hex))
			return fallback("spell or target not available");
		accept();
		// after a hero spell the same unit is asked again for its own action
		battle::Target target = {battle::Destination(BattleHex(hex))};
		cbc->battleMakeSpellAction(battleID, BattleAction::makeHeroSpell(mySide, target, SpellID(spellID)));
	}
	else
	{
		if(type != "auto")
			return fallback("unknown battle action '" + type + "'");
		lastBattleResult["ok"].Bool() = true;
		lastBattleResult["action"] = reply;
		CAdventureAI::activeStack(battleID, stack);
	}
}

// ---------------------------------------------------------------------------
// Dialogs: asked to the controller when it handles dialogs, otherwise default answers

namespace
{
JsonNode choice(int value, const std::string & label)
{
	JsonNode result;
	result["value"].Integer() = value;
	result["label"].String() = label;
	return result;
}

const char * componentTypeName(ComponentType type)
{
	switch(type)
	{
		case ComponentType::PRIM_SKILL: return "primary_skill";
		case ComponentType::SEC_SKILL: return "secondary_skill";
		case ComponentType::RESOURCE: return "resource";
		case ComponentType::RESOURCE_PER_DAY: return "resource_per_day";
		case ComponentType::CREATURE: return "creature";
		case ComponentType::ARTIFACT: return "artifact";
		case ComponentType::SPELL_SCROLL: return "spell_scroll";
		case ComponentType::MANA: return "mana";
		case ComponentType::EXPERIENCE: return "experience";
		case ComponentType::LEVEL: return "level";
		case ComponentType::SPELL: return "spell";
		case ComponentType::MORALE: return "morale";
		case ComponentType::LUCK: return "luck";
		case ComponentType::BUILDING: return "building";
		case ComponentType::HERO_PORTRAIT: return "hero";
		case ComponentType::FLAG: return "flag";
		default: return "none";
	}
}

std::string componentLabel(const Component & component)
{
	std::string label = componentTypeName(component.type);
	if(component.subType.getNum() >= 0)
		label += ":" + component.subType.toString();
	if(component.value)
		label += ":" + std::to_string(*component.value);
	return label;
}
}

void ExternalAI::heroGotLevel(const CGHeroInstance * hero, PrimarySkill pskill, const std::vector<SecondarySkill> & skills, bool moreLevelsFollow, QuestionID questionID)
{
	JsonNode question;
	question["kind"].String() = "level_up";
	question["hero"].Integer() = hero->id.getNum();
	question["level"].Integer() = hero->level;
	question["primary_skill"].String() = PrimarySkill::encode(pskill.getNum());
	question["choices"].Vector();
	for(size_t i = 0; i < skills.size(); ++i)
		question["choices"].Vector().push_back(choice(static_cast<int>(i), SecondarySkill::encode(skills[i].getNum())));
	if(skills.empty())
		question["choices"].Vector().push_back(choice(0, "none"));
	askQuestion(questionID, question, 0);
}

void ExternalAI::commanderGotLevel(const CCommanderInstance * commander, std::vector<ui32> skills, bool moreLevelsFollow, QuestionID questionID)
{
	JsonNode question;
	question["kind"].String() = "commander_level_up";
	question["choices"].Vector();
	for(size_t i = 0; i < std::max<size_t>(skills.size(), 1); ++i)
		question["choices"].Vector().push_back(choice(static_cast<int>(i), "option " + std::to_string(i)));
	askQuestion(questionID, question, 0);
}

void ExternalAI::showBlockingDialog(const std::string & text, const std::vector<Component> & components, QuestionID questionID, const int soundID, bool selection, bool cancel, bool safeToAutoaccept)
{
	JsonNode question;
	question["text"].String() = text;
	question["components"].Vector();
	for(const auto & component : components)
		question["components"].Vector().emplace_back(componentLabel(component));
	question["choices"].Vector();

	int defaultValue = 0;
	if(selection)
	{
		// pick one of the components (numbered from 1); 0 declines when the dialog allows it
		question["kind"].String() = "choose";
		for(size_t i = 0; i < components.size(); ++i)
			question["choices"].Vector().push_back(choice(static_cast<int>(i + 1), componentLabel(components[i])));
		if(cancel)
			question["choices"].Vector().push_back(choice(0, "decline"));
		defaultValue = 1;
	}
	else if(cancel)
	{
		question["kind"].String() = "yes_no";
		question["choices"].Vector().push_back(choice(1, "yes"));
		question["choices"].Vector().push_back(choice(0, "no"));
		defaultValue = 1;
	}
	else
	{
		question["kind"].String() = "acknowledge";
		question["choices"].Vector().push_back(choice(0, "ok"));
	}
	askQuestion(questionID, question, defaultValue);
}

void ExternalAI::showTeleportDialog(const CGHeroInstance * hero, TeleportChannelID channel, TTeleportExitsList exits, bool impassable, QuestionID questionID)
{
	if(impassable)
	{
		addQuestion(questionID);
		answerAsync(questionID, -1);
		return;
	}

	// A hero walking a path through this teleport takes the exit the path was planned with
	int3 planned;
	{
		std::lock_guard lock(mx);
		planned = plannedTeleportExit;
	}
	if(planned.isValid())
	{
		for(size_t i = 0; i < exits.size(); ++i)
		{
			const auto * exitObject = cc->tryGetObj(exits[i].first);
			if(exits[i].second == planned || (exitObject && exitObject->visitablePos() == planned))
			{
				addQuestion(questionID);
				answerAsync(questionID, static_cast<int>(i));
				return;
			}
		}
	}

	JsonNode question;
	question["kind"].String() = "teleport";
	question["hero"].Integer() = hero->id.getNum();
	question["choices"].Vector();
	question["choices"].Vector().push_back(choice(-1, "random"));
	for(size_t i = 0; i < exits.size(); ++i)
	{
		auto entry = choice(static_cast<int>(i), "exit");
		entry["pos"] = tileToJson(exits[i].second);
		question["choices"].Vector().push_back(entry);
	}
	askQuestion(questionID, question, -1);
}

void ExternalAI::showGarrisonDialog(const CArmedInstance * up, const CGHeroInstance * down, QuestionID questionID, const MetaString & customTitle)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
}

void ExternalAI::showMapObjectSelectDialog(QuestionID questionID, const Component & icon, const MetaString & title, const MetaString & description, const std::vector<ObjectInstanceID> & objects)
{
	addQuestion(questionID);
	if(!asyncTasks)
		return;
	asyncTasks->run([this, questionID]()
	{
		std::shared_lock gsLock(CGameState::mutex);
		try
		{
			cc->sendQuestionAnswer(std::nullopt, questionID);
		}
		catch(const std::exception & e)
		{
			logAi->debug("ExternalAI: answer not sent: %s", e.what());
		}
	});
}

void ExternalAI::showRecruitmentDialog(const CGDwelling * dwelling, const CArmedInstance * dst, int level, QuestionID questionID)
{
	// A hero visiting a creature dwelling: the controller may recruit before the dialog closes
	JsonNode question;
	question["kind"].String() = "recruit";
	question["dwelling"].Integer() = dwelling->id.getNum();
	question["hero"].Integer() = dst->id.getNum();
	question["offers"].Vector();
	for(size_t i = 0; i < dwelling->creatures.size(); ++i)
	{
		const auto & [available, creatureIDs] = dwelling->creatures[i];
		for(const auto & creatureID : creatureIDs)
		{
			JsonNode offer;
			offer["creature"].String() = creatureID.toCreature()->getJsonKey();
			offer["creature_id"].Integer() = creatureID.getNum();
			offer["available"].Integer() = available;
			offer["cost"] = resourcesToJson(creatureID.toCreature()->getFullRecruitCost());
			question["offers"].Vector().push_back(offer);
		}
	}
	question["choices"].Vector().push_back(choice(0, "close"));

	const ObjectInstanceID dwellingID = dwelling->id;
	const ObjectInstanceID recruiterID = dst->id;
	askQuestion(questionID, question, 0, [this, dwellingID, recruiterID](const JsonNode & reply)
	{
		const auto * d = dynamic_cast<const CGDwelling *>(cc->tryGetObj(dwellingID));
		const auto * recruiter = dynamic_cast<const CArmedInstance *>(cc->tryGetObj(recruiterID));
		if(!d || !recruiter)
			return;
		for(const auto & order : reply["recruit"].Vector())
		{
			CreatureID creature(static_cast<int32_t>(order["creature"].Integer()));
			int amount = static_cast<int>(order["amount"].Integer());
			for(size_t level = 0; level < d->creatures.size(); ++level)
			{
				if(!vstd::contains(d->creatures[level].second, creature))
					continue;
				vstd::amin(amount, static_cast<int>(d->creatures[level].first));
				vstd::amin(amount, cc->getResourceAmount().affordableCount(creature.toCreature()->getFullRecruitCost()));
				if(amount > 0 && recruiter->getSlotFor(creature).validSlot())
					cc->recruitCreatures(d, recruiter, creature, amount, static_cast<int>(level));
				break;
			}
		}
	});
}

void ExternalAI::showMarketWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
}

void ExternalAI::showUniversityWindow(const IMarket * market, const CGHeroInstance * visitor, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
}

void ExternalAI::showTavernWindow(const CGObjectInstance * object, const CGHeroInstance * visitor, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
}

void ExternalAI::heroExchangeStarted(ObjectInstanceID hero1, ObjectInstanceID hero2, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
}

std::optional<BattleAction> ExternalAI::makeSurrenderRetreatDecision(const BattleID & battleID, const BattleStateInfoForRetreat & battleState)
{
	return std::nullopt;
}
