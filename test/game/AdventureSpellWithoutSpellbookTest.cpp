/*
 * AdventureSpellWithoutSpellbookTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../mock/TinyMapGameTest.h"

#include "../../lib/IGameSettings.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/spells/CSpell.h"

static const SpellID DIMENSION_DOOR(8);

class AdventureSpellWithoutSpellbookTest : public TinyMapGameTest
{
protected:
	CGHeroInstance * startWithScrolls()
	{
		TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
		builder.size(36, false).playerActive(PlayerColor(0)).hero({5, 5, 0}, HeroTypeID(0), PlayerColor(0));
		startWithMap(std::move(builder));

		auto * hero = findHeroByOwner(PlayerColor(0));
		hero->putArtifact(ArtifactPosition::MISC1, gameState()->createArtifact(ArtifactID::SPELL_SCROLL, DIMENSION_DOOR));
		hero->putArtifact(ArtifactPosition::MISC2, gameState()->createArtifact(ArtifactID::SPELL_SCROLL, SpellID::MAGIC_ARROW));
		return hero;
	}
};

TEST_F(AdventureSpellWithoutSpellbookTest, h3MapAllowsAdventureScrollWithoutSpellbook)
{
	const auto * hero = startWithScrolls();
	ASSERT_FALSE(hero->hasSpellbook());

	EXPECT_TRUE(hero->canCastAdventureSpells());
	EXPECT_TRUE(hero->canCastThisSpell(DIMENSION_DOOR.toSpell()));
	EXPECT_FALSE(hero->canCastThisSpell(SpellID(SpellID::MAGIC_ARROW).toSpell())) << "combat spells still need a spellbook";
	EXPECT_FALSE(hero->canCastSpells()) << "battle still needs a spellbook";
}

TEST_F(AdventureSpellWithoutSpellbookTest, settingOffRequiresSpellbook)
{
	overrideSettingBeforeInit(EGameSettings::SPELLS_H3_BUG_ADVENTURE_SPELLS_WITHOUT_SPELLBOOK, false);
	const auto * hero = startWithScrolls();
	ASSERT_FALSE(hero->hasSpellbook());

	EXPECT_FALSE(hero->canCastAdventureSpells());
	EXPECT_FALSE(hero->canCastThisSpell(DIMENSION_DOOR.toSpell()));
}
