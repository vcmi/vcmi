/*
 * ClonePlacementTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BattleTestFixture.h"

namespace
{
const CreatureID pikeman(0);
const CreatureID wolfRider(86); // two-hex
}

/// Clone placement follows H3 search order: hexes in front of the original are checked first, then further rings
class ClonePlacementTest : public BattleTestFixture
{
public:
	void SetUp() override
	{
		BattleTestFixture::SetUp();
		startGame();
		startBattle();
	}

	/// Casts Clone by hero of the same side. Returns position of the clone
	BattleHex cloneHex(const CStack * original)
	{
		CGHeroInstance * hero = original->unitSide() == BattleSide::ATTACKER ? attackerSideHero : defenderSideHero;
		teachSpell(hero, SpellID::CLONE);
		beginCombat();
		EXPECT_TRUE(castAsHero(hero, SpellID::CLONE, original));

		const CStack * clone = battle()->battleGetStackByID(original->cloneID);
		return clone ? clone->getPosition() : BattleHex();
	}
};

TEST_F(ClonePlacementTest, AttackerIsClonedOnDiagonalInFrontOfIt)
{
	const BattleHex position(7, 5);
	const CStack * original = addStack(BattleSide::ATTACKER, pikeman, position, 10);

	EXPECT_EQ(cloneHex(original), position.cloneInDirection(BattleHex::TOP_RIGHT));
}

TEST_F(ClonePlacementTest, DefenderIsClonedOnDiagonalInFrontOfIt)
{
	const BattleHex position(12, 5);
	const CStack * original = addStack(BattleSide::DEFENDER, pikeman, position, 10);

	EXPECT_EQ(cloneHex(original), position.cloneInDirection(BattleHex::TOP_LEFT));
}

TEST_F(ClonePlacementTest, HorizontalNeighboursAreSkippedOnFirstRing)
{
	const BattleHex position(7, 5);
	CStack * original = addStack(BattleSide::ATTACKER, pikeman, position, 10);
	for(auto direction : {BattleHex::TOP_RIGHT, BattleHex::BOTTOM_RIGHT, BattleHex::BOTTOM_LEFT, BattleHex::TOP_LEFT})
		addStack(BattleSide::DEFENDER, pikeman, position.cloneInDirection(direction), 1);

	// second ring also checks hexes behind a blocked one
	const BattleHex expected = position.cloneInDirection(BattleHex::TOP_RIGHT).cloneInDirection(BattleHex::TOP_RIGHT);
	EXPECT_EQ(cloneHex(original), expected);
}

TEST_F(ClonePlacementTest, TwoHexUnitIsSearchedFromItsTail)
{
	const BattleHex position(8, 5);
	CStack * original = addStack(BattleSide::ATTACKER, wolfRider, position, 10);
	const BattleHex tail = original->occupiedHex();

	const BattleHex expected = tail.cloneInDirection(BattleHex::TOP_RIGHT).cloneInDirection(BattleHex::RIGHT);
	const BattleHex result = cloneHex(original);
	EXPECT_EQ(result, expected);
	EXPECT_EQ(battle::Unit::occupiedHex(result, true, BattleSide::ATTACKER), tail.cloneInDirection(BattleHex::TOP_RIGHT));
}

TEST_F(ClonePlacementTest, TwoHexCloneDoesNotOverlapOriginal)
{
	// free hex right in front of the unit, with everything else around it blocked
	CStack * original = addStack(BattleSide::ATTACKER, wolfRider, BattleHex(8, 0), 10);
	addStack(BattleSide::DEFENDER, pikeman, BattleHex(10, 0), 1);
	for(int x = 5; x <= 11; ++x)
		addStack(BattleSide::DEFENDER, pikeman, BattleHex(x, 1), 1);

	const BattleHex result = cloneHex(original);
	ASSERT_TRUE(result.isValid());
	for(const auto & hex : battle::Unit::getHexes(result, true, BattleSide::ATTACKER))
		EXPECT_FALSE(original->coversPos(hex));
}

TEST_F(ClonePlacementTest, CastIsRefusedWithoutRoomNearOriginal)
{
	// moving right from the original past the end of its row leads to the only free hex, which must not be used
	const BattleHex position(13, 5);
	const BattleHex freeHex(1, 6);
	CStack * original = addStack(BattleSide::ATTACKER, pikeman, position, 10);
	for(int x = 1; x < GameConstants::BFIELD_WIDTH - 1; ++x)
		for(int y = 0; y < GameConstants::BFIELD_HEIGHT; ++y)
			if(BattleHex(x, y) != freeHex && !battle()->battleGetUnitByPos(BattleHex(x, y), false))
				addStack(BattleSide::DEFENDER, pikeman, BattleHex(x, y), 1);

	teachSpell(attackerSideHero, SpellID::CLONE);
	beginCombat();
	const int mana = attackerSideHero->mana;

	EXPECT_FALSE(castAsHero(attackerSideHero, SpellID::CLONE, original));
	EXPECT_EQ(attackerSideHero->mana, mana);
}
