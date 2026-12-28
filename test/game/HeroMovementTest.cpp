/*
 * HeroMovementTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../mock/GameHandlerTestServer.h"
#include "../mock/TinyMapGameTest.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/mapping/TerrainTile.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/spells/CSpellHandler.h"
#include "../../lib/spells/Problem.h"
#include "../../lib/spells/adventure/AdventureSpellMechanics.h"
#include "../../lib/bonuses/Bonus.h"
#include "../../lib/pathfinder/CPathfinder.h"
#include "../../lib/pathfinder/PathfinderOptions.h"
#include "../../lib/battle/BattleInfo.h"
#include "../../server/CGameHandler.h"

class HeroMovementTest : public TinyMapGameTest
{
protected:
	const Services * gameServices() override { return LIBRARY; }
};

/// Two towns that share an entrance tile, as found on some SoD maps. The pathfinder only considers the top town.
TEST_F(HeroMovementTest, sharedEntranceInteractsOnlyWithTopTown)
{
	const PlayerColor player(0);
	const int3 townPos(10, 10, 0);
	const int3 entrance(8, 10, 0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(player)
		.town(townPos, FactionID::CASTLE, PlayerColor::NEUTRAL)
		.town(townPos, FactionID::CASTLE, player)
		.hero(int3(9, 11, 0), HeroTypeID(0), player);
	startWithMap(std::move(builder));

	auto towns = findAll<CGTownInstance>();
	ASSERT_EQ(towns.size(), 2);
	auto * neutralTown = towns[0]->getOwner() == player ? towns[1] : towns[0];
	auto * ownTown = towns[0]->getOwner() == player ? towns[0] : towns[1];
	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);

	ASSERT_EQ(neutralTown->visitablePos(), entrance);
	ASSERT_EQ(ownTown->visitablePos(), entrance);
	ASSERT_EQ(map()->getTile(entrance).topVisitableObj(), ownTown->id);
	ASSERT_EQ(hero->visitablePos(), entrance + int3(0, 1, 0));

	if(!neutralTown->stacksCount())
	{
		ASSERT_TRUE(neutralTown->setCreature(SlotID(0), CreatureID(0), 10));
	}
	ASSERT_FALSE(neutralTown->passableFor(player));

	GameHandlerTestServer server(gameState(), player);
	CGameHandler gameHandler(server, gameState());

	ASSERT_TRUE(gameHandler.moveHero(hero->id, hero->convertFromVisitablePos(entrance), EMovementMode::STANDARD, false, player, EPathfindingLayer::LAND));

	EXPECT_EQ(hero->visitablePos(), entrance);
	EXPECT_EQ(ownTown->getVisitingHero(), hero);
	EXPECT_EQ(neutralTown->getVisitingHero(), nullptr);
	EXPECT_EQ(neutralTown->getOwner(), PlayerColor::NEUTRAL);
	EXPECT_EQ(gameState()->getBattle(player), nullptr);
}

/// A hero starting on an entrance shared by two towns of its owner visits only the top town
TEST_F(HeroMovementTest, heroStartingOnSharedEntranceVisitsOnlyTopTown)
{
	const PlayerColor player(0);
	const int3 townPos(10, 10, 0);
	const int3 entrance(8, 10, 0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(player)
		.town(townPos, FactionID::CASTLE, player)
		.town(townPos, FactionID::CASTLE, player)
		.hero(int3(9, 10, 0), HeroTypeID(0), player);
	startWithMap(std::move(builder));

	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(hero->visitablePos(), entrance);

	const auto & tile = map()->getTile(entrance);
	const auto * topTown = gameState()->getTown(tile.objectVisitedBy(hero->id));
	ASSERT_NE(topTown, nullptr);

	EXPECT_EQ(hero->getVisitedTown(), topTown);
	for(const auto * town : findAll<CGTownInstance>())
		EXPECT_EQ(town->getVisitingHero(), town == topTown ? hero : nullptr);
}

/// A hero stays where he stood when visiting another hero. Water Walk lasts only one day, so a visit
/// made from water would leave the hero stranded there.
TEST_F(HeroMovementTest, noVisitFromWaterToHeroStandingOnObject)
{
	const PlayerColor player(0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(player)
		.hero(int3(10, 10, 0), HeroTypeID(0), player)
		.hero(int3(14, 10, 0), HeroTypeID(1), player)
		.keymaster(int3(13, 10, 0), 0);
	startWithMap(std::move(builder));
	revealMap(player);

	CGHeroInstance * walker = nullptr;
	CGHeroInstance * islander = nullptr;
	for(auto * hero : findAll<CGHeroInstance>())
		(hero->getHeroTypeID() == HeroTypeID(0) ? walker : islander) = hero;
	ASSERT_NE(walker, nullptr);
	ASSERT_NE(islander, nullptr);
	// a hero standing on a passable object, as on a Garden of Revelation, leaves two visitable objects on the tile
	ASSERT_EQ(map()->getTile(islander->visitablePos()).visitableObjects.size(), 2);

	// islander stands on a single land tile surrounded by water
	const int3 island = islander->visitablePos();
	for(int x = walker->visitablePos().x + 1; x <= island.x + 1; ++x)
		for(int y = island.y - 1; y <= island.y + 1; ++y)
			if(int3(x, y, 0) != island)
				map()->getTile(int3(x, y, 0)).terrainType = ETerrainId::WATER;

	walker->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::WATER_WALKING, BonusSource::OTHER, 0, BonusSourceID()));
	walker->setMovementPoints(2000);

	CPathsInfo paths(gameState()->getMapSize(), walker);
	auto config = std::make_shared<SingleHeroPathfinderConfig>(paths, *gameState(), walker);
	CPathfinder pathfinder(*gameState(), config);
	pathfinder.calculatePaths();

	ASSERT_TRUE(paths.getNode(island + int3(0, 1, 0), EPathfindingLayer::WATER)->reachable());
	EXPECT_FALSE(paths.getNode(island, EPathfindingLayer::LAND)->reachable());
}

/// The boat is left behind on the tile from which the hero went ashore, so walking on water over that tile would board it again
TEST_F(HeroMovementTest, waterWalkingHeroAvoidsTileOfTheBoatHeLeft)
{
	const PlayerColor player(0);
	const int3 boatTile(11, 15, 0); // the only water tile next to both the landing place and the tent
	const int3 shore(10, 16, 0);
	const int3 tentTile(10, 14, 0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(player)
		.hero(shore + int3(1, 0, 0), HeroTypeID(0), player)
		.keymaster(tentTile, 0);
	startWithMap(std::move(builder));
	revealMap(player);

	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(hero->visitablePos(), shore);

	for(int x = boatTile.x; x < 36; ++x)
		for(int y = 0; y < 36; ++y)
			map()->getTile(int3(x, y, 0)).terrainType = ETerrainId::WATER;
	for(const auto & rock : {int3(9, 13, 0), int3(10, 13, 0), int3(9, 14, 0), int3(9, 15, 0), int3(10, 15, 0)})
		map()->getTile(rock).terrainType = ETerrainId::ROCK;

	hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::WATER_WALKING, BonusSource::OTHER, 0, BonusSourceID()));
	hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::FREE_SHIP_BOARDING, BonusSource::OTHER, 0, BonusSourceID()));

	GameHandlerTestServer server(gameState(), player);
	CGameHandler gameHandler(server, gameState());
	auto moveHero = [&](const int3 & destination, EPathfindingLayer layer)
	{
		return gameHandler.moveHero(hero->id, hero->convertFromVisitablePos(destination), EMovementMode::STANDARD, false, player, layer);
	};

	// sail away: tile of the boat is free when the path is calculated
	gameHandler.createBoat(boatTile, BoatId::CASTLE, player);
	for(int x = boatTile.x; x <= boatTile.x + 2; ++x)
	{
		gameHandler.setMovePoints(hero->id, 3000);
		ASSERT_TRUE(moveHero(int3(x, boatTile.y, 0), EPathfindingLayer::SAIL));
	}
	for(const auto & rock : {int3(11, 13, 0), int3(11, 14, 0), int3(11, 16, 0), int3(11, 17, 0), int3(11, 18, 0)})
		map()->getTile(rock).terrainType = ETerrainId::ROCK;
	gameHandler.setMovePoints(hero->id, 3000);

	CPathsInfo paths(gameState()->getMapSize(), hero);
	CPathfinder(*gameState(), std::make_shared<SingleHeroPathfinderConfig>(paths, *gameState(), hero)).calculatePaths();
	CGPath path;
	ASSERT_TRUE(paths.getPath(path, tentTile)) << "the hero can land elsewhere and walk to the tent";

	for(auto node = path.nodes.rbegin() + 1; node != path.nodes.rend(); ++node)
		ASSERT_TRUE(moveHero(node->coord, node->layer)) << "server rejected step to " << node->coord.toString();
	EXPECT_EQ(hero->visitablePos(), tentTile);
}

TEST_F(HeroMovementTest, boatIsNotSummonedOntoTileOfAnotherHero)
{
	const PlayerColor player(0);
	const int3 casterTile(10, 5, 0);
	const int3 sailorTile(11, 4, 0); // checked by the spell before other tiles of the sea

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(player)
		.hero(casterTile + int3(1, 0, 0), HeroTypeID(0), player)
		.hero(int3(11, 4, 0), HeroTypeID(1), player);
	startWithMap(std::move(builder));
	revealMap(player);

	const auto * caster = findHeroAt(casterTile + int3(1, 0, 0));
	const auto * sailor = findHeroAt(int3(11, 4, 0));
	ASSERT_NE(caster, nullptr);
	ASSERT_NE(sailor, nullptr);

	for(int x = sailorTile.x; x < 36; ++x)
		for(int y = 0; y < 36; ++y)
			map()->getTile(int3(x, y, 0)).terrainType = ETerrainId::WATER;
	ASSERT_EQ(caster->bestLocation(), sailorTile);

	GameHandlerTestServer server(gameState(), player);
	CGameHandler gameHandler(server, gameState());
	gameHandler.createBoat(sailorTile, BoatId::CASTLE, player);
	EXPECT_NE(caster->bestLocation(), sailorTile) << "there is a boat already";

	gameHandler.setMovePoints(sailor->id, 3000);
	ASSERT_TRUE(gameHandler.moveHero(sailor->id, sailor->convertFromVisitablePos(sailorTile), EMovementMode::STANDARD, false, player, EPathfindingLayer::SAIL));
	ASSERT_TRUE(sailor->inBoat());
	EXPECT_NE(caster->bestLocation(), sailorTile) << "there is a hero in a boat";
	EXPECT_TRUE(caster->bestLocation().isValid());
}

TEST_F(HeroMovementTest, cursedGroundBlocksHighLevelAdventureSpells)
{
	const PlayerColor player(0);
	const int3 cursedTile(10, 10, 0);
	const SpellID dimensionDoor(SpellID::decode("core:dimensionDoor"));
	const SpellID viewAir(SpellID::decode("core:viewAir"));

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(player)
		.terrainOverlay(cursedTile, Obj::CURSED_GROUND1)
		.hero(cursedTile + int3(1, 0, 0), HeroTypeID(0), player)
		.heroSpells({dimensionDoor, viewAir})
		.heroEquipped({{ArtifactPosition::SPELLBOOK, ArtifactID::SPELLBOOK}});
	startWithMap(std::move(builder));

	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(hero->visitablePos(), cursedTile);
	hero->mana = 100;

	auto canCast = [&](SpellID spell)
	{
		spells::detail::ProblemImpl problem;
		return spell.toSpell()->getAdventureMechanics().canBeCast(problem, gameState().get(), hero);
	};
	auto moveHero = [&](const int3 & destination)
	{
		TryMoveHero move;
		move.id = hero->id;
		move.result = TryMoveHero::SUCCESS;
		move.start = hero->pos;
		move.end = hero->convertFromVisitablePos(destination);
		move.movePoints = hero->movementPointsRemaining();
		gameState()->apply(move);
	};

	EXPECT_FALSE(canCast(dimensionDoor));
	EXPECT_TRUE(canCast(viewAir));

	moveHero(int3(20, 20, 0));
	EXPECT_TRUE(canCast(dimensionDoor));

	moveHero(cursedTile);
	EXPECT_FALSE(canCast(dimensionDoor));
}


namespace
{
const PlayerColor whirlpoolPlayer(0);
const int3 firstWhirlpool(16, 10, 0); ///< covers tiles 14..16 x 9..10
const int3 secondWhirlpool(28, 10, 0); ///< covers tiles 26..28 x 9..10
const int3 firstWhirlpoolEntrance(14, 10, 0);
const int3 boatPosition(11, 10, 0);
}

/// Hero with a stack of 10 creatures sails next to the first whirlpool; the sea covers everything east of the hero
class WhirlpoolTest : public HeroMovementTest
{
protected:
	CGHeroInstance * hero = nullptr;
	std::unique_ptr<GameHandlerTestServer> server;
	std::unique_ptr<CGameHandler> gameHandler;

	void startWithWhirlpools(const std::vector<int3> & whirlpools, bool protectedHero)
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(36, false)
			.playerActive(whirlpoolPlayer)
			.hero(boatPosition, HeroTypeID(0), whirlpoolPlayer)
			.heroGarrison({{CreatureID(0), 10}});
		for(const auto & whirlpool : whirlpools)
			builder.whirlpool(whirlpool);
		startWithMap(std::move(builder));
		revealMap(whirlpoolPlayer);

		for(int x = boatPosition.x; x < 36; ++x)
			for(int y = 0; y < 36; ++y)
				map()->getTile(int3(x, y, 0)).terrainType = ETerrainId::WATER;

		hero = findHeroByOwner(whirlpoolPlayer);
		ASSERT_NE(hero, nullptr);
		ASSERT_EQ(hero->visitablePos(), boatPosition - int3(1, 0, 0));

		if(protectedHero)
			hero->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::WHIRLPOOL_PROTECTION, BonusSource::OTHER, 0, BonusSourceID()));

		server = std::make_unique<GameHandlerTestServer>(gameState(), whirlpoolPlayer);
		gameHandler = std::make_unique<CGameHandler>(*server, gameState());

		gameHandler->createBoat(boatPosition, BoatId::CASTLE, whirlpoolPlayer);
		ASSERT_TRUE(gameHandler->moveHero(hero->id, hero->convertFromVisitablePos(boatPosition), EMovementMode::STANDARD, false, whirlpoolPlayer, EPathfindingLayer::SAIL));
		ASSERT_TRUE(hero->inBoat());
		for(int x = boatPosition.x + 1; x < firstWhirlpoolEntrance.x; ++x)
			ASSERT_TRUE(sail(int3(x, boatPosition.y, 0), false));
	}

	bool sail(const int3 & destination, bool transit)
	{
		gameHandler->setMovePoints(hero->id, 5000);
		return gameHandler->moveHero(hero->id, hero->convertFromVisitablePos(destination), EMovementMode::STANDARD, transit, whirlpoolPlayer, EPathfindingLayer::SAIL);
	}

	/// Enters the first whirlpool and answers its dialog
	void enterFirstWhirlpool(int32_t answer)
	{
		ASSERT_TRUE(sail(firstWhirlpoolEntrance, false));
		ASSERT_EQ(server->teleportDialogs.size(), 1);
		gameHandler->answerQuestion(server->teleportDialogs.back().questionID, answer, whirlpoolPlayer);
	}

	const CGObjectInstance * whirlpoolAt(const int3 & tile) const
	{
		for(const auto & id : map()->getTile(tile).visitableObjects)
			if(gameState()->getObjInstance(id)->ID == Obj::WHIRLPOOL)
				return gameState()->getObjInstance(id);
		return nullptr;
	}

	CPathsInfo calculatePaths() const
	{
		CPathsInfo paths(gameState()->getMapSize(), hero);
		auto config = std::make_shared<SingleHeroPathfinderConfig>(paths, *gameState(), hero);
		CPathfinder pathfinder(*gameState(), config);
		pathfinder.calculatePaths();
		return paths;
	}
};

TEST_F(WhirlpoolTest, heroWithoutOtherWhirlpoolStaysAndLosesCreatures)
{
	startWithWhirlpools({firstWhirlpool}, false);
	enterFirstWhirlpool(-1);

	EXPECT_EQ(hero->visitablePos(), firstWhirlpoolEntrance);
	EXPECT_EQ(hero->getStackCount(SlotID(0)), 5);
}

TEST_F(WhirlpoolTest, heroWithBlockedExitsStaysAndLosesCreatures)
{
	startWithWhirlpools({firstWhirlpool, secondWhirlpool}, false);
	for(int x = secondWhirlpool.x - 2; x <= secondWhirlpool.x; ++x)
		for(int y = secondWhirlpool.y - 1; y <= secondWhirlpool.y; ++y)
			gameHandler->createBoat(int3(x, y, 0), BoatId::CASTLE, whirlpoolPlayer);

	enterFirstWhirlpool(-1);

	EXPECT_EQ(hero->visitablePos(), firstWhirlpoolEntrance);
	EXPECT_EQ(hero->getStackCount(SlotID(0)), 5);
}

TEST_F(WhirlpoolTest, unprotectedHeroLeavesThroughAnotherWhirlpoolAndLosesCreatures)
{
	startWithWhirlpools({firstWhirlpool, secondWhirlpool}, false);
	const auto * entered = whirlpoolAt(firstWhirlpoolEntrance);
	enterFirstWhirlpool(-1);

	const auto * left = whirlpoolAt(hero->visitablePos());
	ASSERT_NE(left, nullptr);
	EXPECT_NE(left, entered);
	EXPECT_EQ(hero->getStackCount(SlotID(0)), 5);
}

TEST_F(WhirlpoolTest, protectedHeroIsOfferedOnlyOtherWhirlpools)
{
	startWithWhirlpools({firstWhirlpool, secondWhirlpool}, true);
	const auto * entered = whirlpoolAt(firstWhirlpoolEntrance);
	ASSERT_TRUE(sail(firstWhirlpoolEntrance, false));

	ASSERT_EQ(server->teleportDialogs.size(), 1);
	const auto & exits = server->teleportDialogs.back().exits;
	EXPECT_FALSE(exits.empty());
	for(const auto & exit : exits)
		EXPECT_NE(exit.first, entered->id);

	gameHandler->answerQuestion(server->teleportDialogs.back().questionID, 0, whirlpoolPlayer);
	EXPECT_EQ(hero->visitablePos(), exits.front().second);
	EXPECT_EQ(hero->getStackCount(SlotID(0)), 10);
}

TEST_F(WhirlpoolTest, protectedHeroWithoutOtherWhirlpoolStays)
{
	startWithWhirlpools({firstWhirlpool}, true);
	enterFirstWhirlpool(-1);

	EXPECT_EQ(hero->visitablePos(), firstWhirlpoolEntrance);
	EXPECT_EQ(hero->getStackCount(SlotID(0)), 10);
}

/// Transit lets a hero pass over a monolith, but a ship that sails into a whirlpool is always caught by it
TEST_F(WhirlpoolTest, shipCanNotTransitOverWhirlpool)
{
	startWithWhirlpools({firstWhirlpool, secondWhirlpool}, false);
	const int3 start = hero->visitablePos();

	EXPECT_FALSE(sail(firstWhirlpoolEntrance, true));
	EXPECT_EQ(hero->visitablePos(), start);
	EXPECT_EQ(hero->getStackCount(SlotID(0)), 10);
}

TEST_F(WhirlpoolTest, pathfinderDoesNotTeleportWithoutOtherWhirlpool)
{
	startWithWhirlpools({firstWhirlpool}, true);
	const auto paths = calculatePaths();

	for(int x = firstWhirlpool.x - 2; x <= firstWhirlpool.x; ++x)
		for(int y = firstWhirlpool.y - 1; y <= firstWhirlpool.y; ++y)
			EXPECT_FALSE(paths.getNode(int3(x, y, 0), EPathfindingLayer::SAIL)->isTeleportAction()) << int3(x, y, 0).toString();
}

TEST_F(WhirlpoolTest, pathfinderDoesNotSailOverWhirlpool)
{
	startWithWhirlpools({firstWhirlpool, secondWhirlpool}, true);
	const auto paths = calculatePaths();

	for(int x = 0; x < 36; ++x)
	{
		for(int y = 0; y < 36; ++y)
		{
			const auto * node = paths.getNode(int3(x, y, 0), EPathfindingLayer::SAIL);
			if(node->reachable() && node->theNodeBefore && whirlpoolAt(node->theNodeBefore->coord))
			{
				EXPECT_TRUE(node->isTeleportAction()) << node->coord.toString();
			}
		}
	}
}

TEST_F(WhirlpoolTest, pathfinderTeleportsOnlyIntoAnotherWhirlpool)
{
	startWithWhirlpools({firstWhirlpool, secondWhirlpool}, true);
	const auto paths = calculatePaths();
	bool teleportFound = false;

	for(const auto & whirlpool : {firstWhirlpool, secondWhirlpool})
	{
		for(int x = whirlpool.x - 2; x <= whirlpool.x; ++x)
		{
			for(int y = whirlpool.y - 1; y <= whirlpool.y; ++y)
			{
				const auto * node = paths.getNode(int3(x, y, 0), EPathfindingLayer::SAIL);
				if(!node->isTeleportAction())
					continue;

				teleportFound = true;
				ASSERT_NE(node->theNodeBefore, nullptr);
				EXPECT_NE(whirlpoolAt(node->theNodeBefore->coord), whirlpoolAt(node->coord)) << node->coord.toString();
			}
		}
	}
	EXPECT_TRUE(teleportFound);
}

namespace
{
const PlayerColor garrisonPlayer(0);
const int3 garrisonPos(10, 10, 0); ///< covers tiles 8..10 x 10
const int3 garrisonEntrance(9, 10, 0);
const int3 monsterBehindGarrison(9, 9, 0); ///< its zone of control covers the garrison entrance
}

/// Neutral garrison in a wall of rock, with a monster right behind it and the hero in front of it
class GarrisonBehindMonsterTest : public HeroMovementTest
{
protected:
	CGHeroInstance * hero = nullptr;

	/// Without a garrison, the wall has a one-tile gap at its entrance with a hidden map event
	void start(bool hasGarrison, bool garrisonHasTroops = false)
	{
		std::vector<std::pair<CreatureID, uint16_t>> troops;
		if(garrisonHasTroops)
			troops.emplace_back(CreatureID(0), 10);

		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder
			.size(36, false)
			.playerActive(garrisonPlayer);
		if(hasGarrison)
			builder.garrison(garrisonPos, PlayerColor::NEUTRAL, troops, false);
		else
			builder.event(garrisonEntrance);
		builder
			.monster(monsterBehindGarrison, CreatureID::AZURE_DRAGON, 50, 4) // savage and much stronger than the hero, so it always fights
			.hero(int3(10, 13, 0), HeroTypeID(0), garrisonPlayer);
		startWithMap(std::move(builder));
		revealMap(garrisonPlayer);

		for(int x = 0; x < 36; ++x)
			if(hasGarrison ? (x < garrisonPos.x - 2 || x > garrisonPos.x) : x != garrisonEntrance.x)
				map()->getTile(int3(x, garrisonPos.y, 0)).terrainType = ETerrainId::ROCK;

		hero = findHeroByOwner(garrisonPlayer);
		ASSERT_NE(hero, nullptr);
	}

	CPathsInfo calculatePaths() const
	{
		CPathsInfo paths(gameState()->getMapSize(), hero);
		CPathfinder(*gameState(), std::make_shared<SingleHeroPathfinderConfig>(paths, *gameState(), hero)).calculatePaths();
		return paths;
	}

	/// Army that the hero fights first after stepping onto the garrison entrance
	const CArmedInstance * firstEnemyAtEntrance()
	{
		GameHandlerTestServer server(gameState(), garrisonPlayer);
		CGameHandler gameHandler(server, gameState());
		for(const auto & tile : {int3(9, 12, 0), int3(9, 11, 0), garrisonEntrance})
			EXPECT_TRUE(gameHandler.moveHero(hero->id, hero->convertFromVisitablePos(tile), EMovementMode::STANDARD, false, garrisonPlayer, EPathfindingLayer::LAND)) << tile.toString();
		const auto * battle = gameState()->getBattle(garrisonPlayer);
		return battle ? battle->getSideArmy(BattleSide::DEFENDER) : nullptr;
	}
};

TEST_F(GarrisonBehindMonsterTest, monsterIsNotReachableThroughGarrisonWithTroops)
{
	start(true, true);
	const auto paths = calculatePaths();

	EXPECT_EQ(paths.getNode(garrisonEntrance, EPathfindingLayer::LAND)->action, EPathNodeAction::BATTLE);
	EXPECT_FALSE(paths.getNode(monsterBehindGarrison, EPathfindingLayer::LAND)->reachable());
}

TEST_F(GarrisonBehindMonsterTest, monsterIsReachableThroughEmptyGarrison)
{
	start(true, false);
	const auto paths = calculatePaths();

	EXPECT_EQ(paths.getNode(garrisonEntrance, EPathfindingLayer::LAND)->action, EPathNodeAction::BATTLE);
	EXPECT_TRUE(paths.getNode(monsterBehindGarrison, EPathfindingLayer::LAND)->reachable());
	EXPECT_FALSE(paths.getNode(monsterBehindGarrison + int3(0, -2, 0), EPathfindingLayer::LAND)->reachable()) << "only the guard can be reached from the guarded garrison";
}

TEST_F(GarrisonBehindMonsterTest, monsterAttacksBeforeGarrisonWithTroops)
{
	start(true, true);
	const auto * enemy = firstEnemyAtEntrance();
	ASSERT_NE(enemy, nullptr);
	EXPECT_EQ(enemy->pos, monsterBehindGarrison);
}

TEST_F(GarrisonBehindMonsterTest, monsterAttacksBeforeEmptyGarrison)
{
	start(true, false);
	const auto * enemy = firstEnemyAtEntrance();
	ASSERT_NE(enemy, nullptr);
	EXPECT_EQ(enemy->pos, monsterBehindGarrison);
}

TEST_F(GarrisonBehindMonsterTest, monsterIsReachableThroughHiddenEvent)
{
	start(false);
	const auto paths = calculatePaths();

	EXPECT_EQ(paths.getNode(garrisonEntrance, EPathfindingLayer::LAND)->action, EPathNodeAction::BATTLE);
	EXPECT_TRUE(paths.getNode(monsterBehindGarrison, EPathfindingLayer::LAND)->reachable()) << "pathfinder does not reveal hidden events";
}

/// Monster whose only free neighbour is the entrance of a mine, which the hero would stop at
TEST_F(HeroMovementTest, monsterIsNotReachableThroughGuardedMineEntrance)
{
	const PlayerColor player(0);
	const int3 mineEntrance(9, 10, 0);
	const int3 monsterPos(10, 11, 0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(36, false)
		.playerActive(player)
		.abandonedMine(int3(10, 10, 0))
		.monster(monsterPos, CreatureID::AZURE_DRAGON, 50, 4)
		.hero(int3(5, 20, 0), HeroTypeID(0), player);
	startWithMap(std::move(builder));
	revealMap(player);

	ASSERT_EQ(findFirst<CGMine>()->visitablePos(), mineEntrance);
	for(int dx = -1; dx <= 1; ++dx)
		for(int dy = -1; dy <= 1; ++dy)
			if(!map()->getTile(monsterPos + int3(dx, dy, 0)).blocked() && monsterPos + int3(dx, dy, 0) != mineEntrance)
				map()->getTile(monsterPos + int3(dx, dy, 0)).terrainType = ETerrainId::ROCK;

	auto * hero = findHeroByOwner(player);
	ASSERT_NE(hero, nullptr);
	CPathsInfo paths(gameState()->getMapSize(), hero);
	CPathfinder(*gameState(), std::make_shared<SingleHeroPathfinderConfig>(paths, *gameState(), hero)).calculatePaths();

	const auto * entranceNode = paths.getNode(mineEntrance, EPathfindingLayer::LAND);
	EXPECT_TRUE(entranceNode->reachable()) << "hero may step onto the mine and fight its guard";
	EXPECT_EQ(entranceNode->action, EPathNodeAction::BATTLE);
	EXPECT_FALSE(paths.getNode(monsterPos, EPathfindingLayer::LAND)->reachable()) << "path to the guard can not lead through the mine";
}
