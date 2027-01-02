/*
 * HeroPlaceholderTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "GameStateTest.h"

#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapping/CMap.h"

class HeroPlaceholderTest : public GameStateTest
{
};

TEST_F(HeroPlaceholderTest, givesStartingItems)
{
	startTestGame();

	auto heroes = map->getObjects<CGHeroInstance>();
	ASSERT_FALSE(heroes.empty());
	CGHeroInstance & hero = *heroes.front();

	const CreatureID pikeman(0);
	const ArtifactID centaurAxe(7);
	const SpellID magicArrow(SpellID::MAGIC_ARROW);

	CGHeroPlaceholder placeholder(gameState.get());
	placeholder.startingArmy = {CStackBasicDescriptor(), CStackBasicDescriptor(pikeman, 10)};
	placeholder.startingArtifacts = {centaurAxe};
	placeholder.startingScrolls = {magicArrow};
	placeholder.giveStartingItems(hero);

	EXPECT_EQ(hero.stacksCount(), 1) << "starting army must replace previous army of the hero";
	ASSERT_TRUE(hero.hasStackAtSlot(SlotID(1)));
	EXPECT_EQ(hero.getStack(SlotID(1)).getId(), pikeman);
	EXPECT_EQ(hero.getStack(SlotID(1)).getCount(), 10);
	EXPECT_TRUE(hero.hasArt(centaurAxe));
	EXPECT_TRUE(hero.hasScroll(magicArrow, false));
}
