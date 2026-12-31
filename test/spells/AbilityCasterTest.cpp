/*
 * AbilityCasterTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "mock/mock_battle_Unit.h"
#include "mock/mock_BonusBearer.h"
#include "mock/mock_spells_Spell.h"

#include "../../lib/spells/AbilityCaster.h"
#include "../../lib/bonuses/BonusParameters.h"

namespace test
{
using namespace ::spells;
using namespace ::testing;


class AbilityCasterTest : public Test
{
public:
	std::shared_ptr<AbilityCaster> subject;

	StrictMock<UnitMock> actualCaster;
	BonusBearerMock casterBonuses;
	StrictMock<SpellMock> spellMock;

protected:
	void SetUp() override
	{
		ON_CALL(actualCaster, getAllBonuses(_, _)).WillByDefault(Invoke(&casterBonuses, &BonusBearerMock::getAllBonuses));
		ON_CALL(actualCaster, getTreeVersion()).WillByDefault(Invoke(&casterBonuses, &BonusBearerMock::getTreeVersion));
	}

	/// Makes the cast spell a level 1 air spell
	void setupAirSpell()
	{
		EXPECT_CALL(spellMock, getLevel()).WillRepeatedly(Return(1));
		EXPECT_CALL(spellMock, forEachSchool(_)).WillRepeatedly(Invoke([](const spells::Spell::SchoolCallback & cb)
		{
			bool stop = false;
			cb(SpellSchool::AIR, stop);
		}));
		EXPECT_CALL(actualCaster, getAllBonuses(_, _)).Times(AtLeast(1));
		EXPECT_CALL(actualCaster, getTreeVersion()).Times(AtLeast(0));
	}

	void addSchoolBonus(SpellSchool school, bool affectsCreatures)
	{
		auto bonus = std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::MAGIC_SCHOOL_SKILL, BonusSource::OTHER, 2, BonusSourceID(), BonusSubtypeID(school));
		if(affectsCreatures)
			bonus->parameters = std::make_shared<BonusParameters>(true);
		casterBonuses.addNewBonus(bonus);
	}

	void setupSubject(int skillLevel)
	{
		subject = std::make_shared<AbilityCaster>(&actualCaster, skillLevel);
	}
};

TEST_F(AbilityCasterTest, NonMagicAbilityIgnoresBonuses)
{
	EXPECT_CALL(spellMock, getLevel()).WillRepeatedly(Return(0));
	setupSubject(1);

	EXPECT_EQ(subject->getSpellSchoolLevel(&spellMock), 1);
}

TEST_F(AbilityCasterTest, MagicAbilityAffectedByGenericBonus)
{
	setupAirSpell();
	addSchoolBonus(SpellSchool::ANY, true);
	setupSubject(1);

	EXPECT_EQ(subject->getSpellSchoolLevel(&spellMock), 2);
}

TEST_F(AbilityCasterTest, MagicAbilityAffectedBySchoolBonus)
{
	setupAirSpell();
	addSchoolBonus(SpellSchool::AIR, true);
	setupSubject(1);

	EXPECT_EQ(subject->getSpellSchoolLevel(&spellMock), 2);
}

TEST_F(AbilityCasterTest, MagicAbilityIgnoresBonusesForHeroesOnly)
{
	setupAirSpell();
	addSchoolBonus(SpellSchool::ANY, false);
	addSchoolBonus(SpellSchool::AIR, false);
	setupSubject(1);

	EXPECT_EQ(subject->getSpellSchoolLevel(&spellMock), 1);
}

}
