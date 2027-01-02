/*
 * PyramidTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../quest/QuestTest.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CRewardableObject.h"
#include "../../lib/networkPacks/PacksForClientBattle.h"
#include "../../lib/texts/ITranslator.h"

class PyramidTest : public QuestTest
{
protected:
	const Services * gameServices() override { return LIBRARY; }
};

/// In H3 a spell is lost for everybody if the hero who defeated the guards can not learn it
TEST_F(PyramidTest, IsEmptiedByHeroWhoCanNotLearnSpell)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder.size(36, false)
		.playerActive(PlayerColor(0))
		.hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0))
		.pyramid({10, 10, 0});
	startWithMap(std::move(builder));

	auto * hero = findFirst<CGHeroInstance>();
	auto * pyramid = findFirst<CRewardableObject>();
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(pyramid, nullptr);
	hero->setSecSkillLevel(SecondarySkill::WISDOM, 0, ChangeValueMode::ABSOLUTE);

	pyramid->clearSlots(); // guards are defeated
	BattleResult result;
	result.winner = BattleSide::ATTACKER;
	pyramid->battleFinished(gameEvents(), hero, result);

	visit(hero, pyramid);
	EXPECT_EQ(gameEvents().infoWindows.back().text.toString(LIBRARY->staticTexts()), LIBRARY->staticTexts()->translate("core.advevent.107")) << "pyramid is not empty";
}
