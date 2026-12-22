/*
 * DimensionDoorPathsTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 */
#include "StdInc.h"

#include "AI/Nullkiller2/Engine/Nullkiller.h"
#include "AI/Nullkiller2/Pathfinding/AIPathfinder.h"

#include "mock/TinyH3MBuilder.h"
#include "nullkiller2/NullkillerTest.h"

#include "lib/mapObjects/CGHeroInstance.h"
#include "lib/spells/CSpell.h"
#include "lib/spells/ISpellMechanics.h"
#include "lib/spells/adventure/DimensionDoorEffect.h"

namespace
{
const PlayerColor PLAYER(0);
const int MAP_SIZE = 36;
const SpellID DIMENSION_DOOR(8);

class Nullkiller2_Pathfinding_DimensionDoorPaths : public NullkillerTest
{
};
}

TEST_F(Nullkiller2_Pathfinding_DimensionDoorPaths, landingsFromEveryWalkedTileAreReachable)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.size(MAP_SIZE, false)
		.playerActive(PLAYER)
		.hero({19, 18, 0}, HeroTypeID(0), PLAYER)
		.heroGarrison({{CreatureID(27), 1}})
		.heroPrimary(10, 10, 10, 50)
		.heroSecondarySkills({{SecondarySkill::AIR_MAGIC, 3}})
		.heroEquipped({{ArtifactPosition::SPELLBOOK, ArtifactID::SPELLBOOK}})
		.heroSpells({DIMENSION_DOOR});
	startWithMap(std::move(builder));
	revealMap(PLAYER);

	auto * hero = findHeroByOwner(PLAYER);
	ASSERT_NE(hero, nullptr);
	const auto * effect = DIMENSION_DOOR.toSpell()->getAdventureMechanics().getEffectAs<DimensionDoorEffect>(hero);
	ASSERT_NE(effect, nullptr);

	// one cast that leaves too little movement for a step after landing, so tiles beyond the range
	// are reached only by walking one tile before the cast
	hero->mana = hero->getSpellCost(DIMENSION_DOOR.toSpell());
	hero->setMovementPoints(effect->getMovementPointsTaken() + 50);
	const int walked = 1;
	const int3 center = hero->visitablePos();
	const int reachX = walked + effect->getRangeX();
	const int reachY = walked + effect->getRangeY();
	ASSERT_LT(center.x + reachX, MAP_SIZE);
	ASSERT_LT(center.y + reachY, MAP_SIZE);
	ASSERT_GE(center.x - reachX, 0);
	ASSERT_GE(center.y - reachY, 0);

	const auto gateway = makeGateway(PLAYER);
	auto & ai = *gateway->nullkiller;
	NK2AI::NullkillerTestAccess::prepareState(ai);

	// a walked tile in every direction adds the leading edge of its range
	int checked = 0;
	for(int x = center.x - reachX; x <= center.x + reachX; ++x)
	{
		for(int y = center.y - reachY; y <= center.y + reachY; ++y)
		{
			const int3 tile(x, y, 0);
			if(tile == center)
				continue;

			const auto paths = ai.pathfinder->getPathInfo(tile);
			EXPECT_TRUE(std::ranges::any_of(paths, [hero](const NK2AI::AIPath & path){ return path.targetHero == hero && path.turn() == 0; }))
				<< tile.toString();
			++checked;
		}
	}
	EXPECT_GT(checked, 0);
}
