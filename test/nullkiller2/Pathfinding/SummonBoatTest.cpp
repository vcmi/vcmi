/*
 * SummonBoatTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/Goals/AdventureSpellCast.h"
#include "AI/Nullkiller2/Pathfinding/Actions/BoatActions.h"

#include "mock/GameHandlerTestClient.h"
#include "mock/GameHandlerTestServer.h"
#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/mapObjects/MiscObjects.h"
#include "lib/mapping/CMap.h"
#include "server/CGameHandler.h"

namespace
{
const PlayerColor PLAYER(0);
const SpellID SUMMON_BOAT(0);
const int SHORE_X = 10; ///< the sea covers everything east of it

/// Heroes on a shore who can summon a boat
class Nullkiller2_Pathfinding_SummonBoat : public NullkillerTest
{
protected:
	std::vector<CGHeroInstance *> heroes;
	std::unique_ptr<GameHandlerTestServer> server;
	std::unique_ptr<CGameHandler> gameHandler;

	void startOnShore(const std::vector<std::pair<int3, uint16_t>> & heroTilesAndArmies)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false).playerActive(PLAYER);
		int heroType = 0;
		for(const auto & [tile, army] : heroTilesAndArmies)
			builder
				.hero(tile + int3(1, 0, 0), HeroTypeID(heroType++), PLAYER)
				.heroGarrison({{CreatureID::ARCHER, army}})
				.heroSecondarySkills({{SecondarySkill::WATER_MAGIC, 3}})
				.heroSpells({SUMMON_BOAT})
				.heroEquipped({{ArtifactPosition::SPELLBOOK, ArtifactID::SPELLBOOK}});
		startWithMap(std::move(builder));
		revealMap(PLAYER);

		for(int x = SHORE_X + 1; x < 36; ++x)
			for(int y = 0; y < 36; ++y)
				map()->getTile(int3(x, y, 0)).terrainType = ETerrainId::WATER;

		for(const auto & [tile, army] : heroTilesAndArmies)
		{
			auto * hero = findHeroAt(tile + int3(1, 0, 0));
			ASSERT_NE(hero, nullptr);
			hero->mana = 200;
			hero->setMovementPoints(2000);
			heroes.push_back(hero);
		}

		server = std::make_unique<GameHandlerTestServer>(gameState(), PLAYER);
		gameHandler = std::make_unique<CGameHandler>(*server, gameState());
	}
};
}

TEST_F(Nullkiller2_Pathfinding_SummonBoat, planUsesExistingBoatMovedByTheSpell)
{
	startOnShore({{int3(SHORE_X, 5, 0), 10}});
	gameHandler->createBoat(int3(30, 30, 0), BoatId::CASTLE, PLAYER);
	const auto * boat = findFirst<CGBoat>();
	ASSERT_NE(boat, nullptr);

	GameHandlerTestClient client(gameState(), PLAYER);
	auto gateway = makeGateway(PLAYER, &client);
	auto & ai = *gateway->nullkiller;
	NK2AI::NullkillerTestAccess::prepareState(ai);

	EXPECT_THROW(NK2AI::Goals::AdventureSpellCast(heroes[0], SUMMON_BOAT).accept(gateway.get()), NK2AI::goalFulfilledException);
	const int3 boatPos = boat->visitablePos();
	ASSERT_NE(boatPos, int3(30, 30, 0)) << "the spell must move the boat";

	NK2AI::NullkillerTestAccess::updateState(ai);
	const auto paths = ai.pathfinder->getPathInfo(boatPos);
	ASSERT_FALSE(paths.empty());
	for(const auto & path : paths)
		for(const auto & node : path.nodes)
			EXPECT_FALSE(node.coord == boatPos && std::dynamic_pointer_cast<const NK2AI::AIPathfinding::SummonBoatAction>(node.specialAction)) << path.toString();
}

TEST_F(Nullkiller2_Pathfinding_SummonBoat, heroesDoNotMeetOnTileWhereBoatHasToAppear)
{
	startOnShore({{int3(SHORE_X, 5, 0), 100}, {int3(SHORE_X, 9, 0), 50}});
	auto * sailor = heroes[0];
	gameHandler->createBoat(int3(SHORE_X + 1, 5, 0), BoatId::CASTLE, PLAYER);
	// away from the shore, where the other hero could reach him without a boat
	for(int x = SHORE_X + 1; x <= SHORE_X + 4; ++x)
	{
		gameHandler->setMovePoints(sailor->id, 2000);
		ASSERT_TRUE(gameHandler->moveHero(sailor->id, sailor->convertFromVisitablePos(int3(x, 5, 0)), EMovementMode::STANDARD, false, PLAYER, EPathfindingLayer::SAIL));
	}
	gameHandler->setMovePoints(sailor->id, 2000);

	auto gateway = makeGateway(PLAYER);
	auto & ai = *gateway->nullkiller;
	NK2AI::NullkillerTestAccess::prepareState(ai);

	bool summonsBoat = false;
	for(int y = 0; y < 20; ++y)
	{
		for(const auto & path : ai.pathfinder->getPathInfo(int3(SHORE_X + 1, y, 0)))
		{
			for(auto node = path.nodes.begin(); node != path.nodes.end(); ++node)
			{
				if(!std::dynamic_pointer_cast<const NK2AI::AIPathfinding::SummonBoatAction>(node->specialAction))
					continue;

				summonsBoat = true;
				// nodes are executed from the last one, so the closest node of another hero is the tile he waits on
				std::set<const CGHeroInstance *> checkedHeroes = {node->targetHero};
				for(auto earlier = node + 1; earlier != path.nodes.end(); ++earlier)
				{
					if(checkedHeroes.insert(earlier->targetHero).second)
					{
						EXPECT_NE(earlier->coord, node->coord) << path.toString();
					}
				}
			}
		}
	}
	EXPECT_TRUE(summonsBoat) << "a boat can still be summoned when nobody waits on its tile";
}
