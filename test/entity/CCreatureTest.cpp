/*
 * CCreatureTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../../lib/GameLibrary.h"
#include "../../lib/battle/CombatValue.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/CCreatureHandler.h"
#include "../../lib/json/JsonNode.h"

namespace test
{

using namespace ::testing;

class CCreatureTest : public Test
{
public:
	MOCK_METHOD4(registarCb, void(int32_t, int32_t, const std::string &, const std::string &));
protected:
	std::shared_ptr<CCreature> subject;

	void SetUp() override
	{
		subject = std::make_shared<CCreature>();
	}
};

TEST_F(CCreatureTest, RegistersIcons)
{
	subject->iconIndex = 4242;
	subject->smallIconName = "Test1";
	subject->largeIconName = "Test2";

	auto cb = [this](auto && PH1, auto && PH2, auto && PH3, auto && PH4) 
	{
		registarCb(std::forward<decltype(PH1)>(PH1), std::forward<decltype(PH2)>(PH2), std::forward<decltype(PH3)>(PH3), std::forward<decltype(PH4)>(PH4));
	};

	EXPECT_CALL(*this, registarCb(Eq(4242), Eq(0), "CPRSMALL", "Test1"));
	EXPECT_CALL(*this, registarCb(Eq(4242), Eq(0), "TWCRPORT", "Test2"));

	subject->registerIcons(cb);
}

}

TEST(CombatValueTest, doesNotDependOnBannedCreatures)
{
	std::vector<CCreature *> banned;
	for(const auto * creature : LIBRARY->creh->getObjects())
	{
		if(creature->getModScope() == ModScope::scopeBuiltin() && !creature->special)
			banned.push_back(const_cast<CCreature *>(creature));
	}
	ASSERT_FALSE(banned.empty());

	const auto * angel = CreatureID(13).toCreature();
	const auto expected = CombatValue(*LIBRARY).getAIValue(angel);

	for(auto * creature : banned)
		creature->special = true;

	const auto withBans = CombatValue(*LIBRARY).getAIValue(angel);

	for(auto * creature : banned)
		creature->special = false;

	EXPECT_GT(expected, 0);
	EXPECT_EQ(withBans, expected);
}
