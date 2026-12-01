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
#include "../../lib/networkPacks/PacksForServer.h"
#include "../../lib/pathfinder/CGPathNode.h"
#include "../../lib/pathfinder/PathfinderCache.h"
#include "../../lib/pathfinder/PathfinderOptions.h"
#include "../../lib/serializer/CTypeList.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <unistd.h>

namespace
{
constexpr int PROTOCOL_VERSION = 1;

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
		if(questionID != QuestionID(-1))
			cc->selectionMade(selection, questionID);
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
	sendMessage(hello);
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
			sendMessage(state);
			action = receiveMessage();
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
			break; // teleports are not supported yet

		bool transit = next.layer == EPathfindingLayer::AIR;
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
// Dialogs: answered with simple defaults for now

void ExternalAI::heroGotLevel(const CGHeroInstance * hero, PrimarySkill pskill, const std::vector<SecondarySkill> & skills, bool moreLevelsFollow, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
}

void ExternalAI::commanderGotLevel(const CCommanderInstance * commander, std::vector<ui32> skills, bool moreLevelsFollow, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
}

void ExternalAI::showBlockingDialog(const std::string & text, const std::vector<Component> & components, QuestionID questionID, const int soundID, bool selection, bool cancel, bool safeToAutoaccept)
{
	addQuestion(questionID);
	// yes/no -> yes; choice -> first option (choices are numbered from 1)
	answerAsync(questionID, 1);
}

void ExternalAI::showTeleportDialog(const CGHeroInstance * hero, TeleportChannelID channel, TTeleportExitsList exits, bool impassable, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, -1);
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
		cc->sendQuestionAnswer(std::nullopt, questionID);
	});
}

void ExternalAI::showRecruitmentDialog(const CGDwelling * dwelling, const CArmedInstance * dst, int level, QuestionID questionID)
{
	addQuestion(questionID);
	answerAsync(questionID, 0);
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
