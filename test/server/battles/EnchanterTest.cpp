/*
 * EnchanterTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "BattleTestFixture.h"

#include "../../../lib/bonuses/Bonus.h"

/// Enchanters of one side share a cooldown, so only one of them casts, but as in H3 the others that
/// can act play the cast animation along with it
class EnchanterTest : public BattleTestFixture
{
public:
	std::vector<RecordedCast> castsBy(const CStack * caster) const
	{
		std::vector<RecordedCast> result;
		for(const auto & cast : server.casts)
			if(cast.announcement.casterStack == static_cast<si32>(caster->unitId()))
				result.push_back(cast);
		return result;
	}
};

TEST_F(EnchanterTest, OtherEnchantersThatCanActPlayCastAnimation)
{
	startGame();
	startBattle();

	CStack * first = addStack(BattleSide::DEFENDER, creatureByName("core:enchanter"), BattleHex(14, 1), 10);
	CStack * second = addStack(BattleSide::DEFENDER, creatureByName("core:enchanter"), BattleHex(14, 3), 10);
	CStack * paralyzed = addStack(BattleSide::DEFENDER, creatureByName("core:enchanter"), BattleHex(14, 7), 10);
	addStack(BattleSide::ATTACKER, creatureByName("core:enchanter"), BattleHex(2, 9), 1);
	addStack(BattleSide::ATTACKER, creatureByName("core:pikeman"), BattleHex(2, 5), 10);

	paralyzed->addNewBonus(std::make_shared<Bonus>(BonusDuration::PERMANENT, BonusType::NOT_ACTIVE, BonusSource::OTHER, 0, BonusSourceID()));
	// keeps the enemy enchanter from casting, so only casts of the defender are recorded
	battle()->getSide(BattleSide::ATTACKER).enchanterCounter = 10;

	beginCombat();
	endRound();

	std::vector<RecordedCast> casts;
	for(const CStack * enchanter : {first, second, paralyzed})
		for(const auto & cast : castsBy(enchanter))
			casts.push_back(cast);

	ASSERT_EQ(casts.size(), 1u) << "enchanters of one side share their cooldown";

	const auto & supporters = casts.front().announcement.supportingCasters;
	const auto casterID = static_cast<uint32_t>(casts.front().announcement.casterStack);
	const uint32_t otherActive = casterID == first->unitId() ? second->unitId() : first->unitId();

	EXPECT_EQ(supporters, std::vector<ui32>{otherActive});
}
