/*
 * CQuestSeerTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "QuestScenarios.h"
#include "QuestTest.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjects/CGCreature.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/entities/hero/CHeroClass.h"
#include "../../lib/texts/CGeneralTextHandler.h"

// Seer hut behaviour as a player would experience it: visiting, accepting,
// re-visiting, completing, and the various ways missions can be satisfied.

using namespace QuestScenarios;

class QuestSeerTest : public QuestTest {};

TEST_F(QuestSeerTest, Level_passesAtThreshold)
{
	// A level-5 hero can satisfy the "reach level 3" seer but not "reach level 10".
	auto s = seerLevel();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	const auto * hero = findHeroAt(s.heroPos);
	ASSERT_NE(hero, nullptr);
	EXPECT_GE(hero->level, 3u) << "scenario assumes hero is at least level 3 from its starting XP";

	const auto * easy = expectAt<SeerHut>(s.questPos);
	const auto * hard = expectAt<SeerHut>(s.questPos2);

	EXPECT_TRUE (easy->getQuest().checkQuest(hero));
	EXPECT_FALSE(hard->getQuest().checkQuest(hero));
}

TEST_F(QuestSeerTest, PrimarySkill_passesAtThreshold)
{
	// A hero with attack=5 satisfies the "reach attack 3" seer but not the
	// "reach attack 10" one.
	auto s = seerPrimarySkill();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	const auto * hero = findHeroAt(s.heroPos);
	ASSERT_NE(hero, nullptr);

	const auto * easy = expectAt<SeerHut>(s.questPos);
	const auto * hard = expectAt<SeerHut>(s.questPos2);

	EXPECT_TRUE (easy->getQuest().checkQuest(hero));
	EXPECT_FALSE(hard->getQuest().checkQuest(hero));
}

TEST_F(QuestSeerTest, BringHero_passesWhenHeroPresent)
{
	// A seer asking for hero Tyris is satisfied when Tyris visits, but not when
	// a different hero (Christian) does.
	auto s = seerHero();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	const auto * christian = findHeroAt(s.heroPos);
	const auto * tyris     = findHeroAt(s.secondHeroPos);
	ASSERT_NE(christian, nullptr);
	ASSERT_NE(tyris,     nullptr);

	const auto * seer = expectAt<SeerHut>(s.questPos);

	EXPECT_FALSE(seer->getQuest().checkQuest(christian)) << "Christian is not the target hero";
	EXPECT_TRUE (seer->getQuest().checkQuest(tyris))     << "Tyris is the target hero";
}

TEST_F(QuestSeerTest, BringPlayer_passesForCorrectColor)
{
	// A seer that asks for the blue player is satisfied only when a blue hero
	// visits — a red hero of the same scenario fails.
	auto s = seerPlayer();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	const auto * red  = findHeroByOwner(PlayerColor(0));
	const auto * blue = findHeroByOwner(PlayerColor(1));
	ASSERT_NE(red,  nullptr);
	ASSERT_NE(blue, nullptr);

	const auto * seer = expectAt<SeerHut>(s.questPos);

	EXPECT_FALSE(seer->getQuest().checkQuest(red))  << "red is not the target colour";
	EXPECT_TRUE (seer->getQuest().checkQuest(blue)) << "blue is the target colour";
}

TEST_F(QuestSeerTest, KillCreature_satisfiedAfterCreatureRemoved)
{
	// A "slay the dragons" quest stays open while the target stack is alive
	// and switches to "completed" once the player has defeated it.
	auto s = seerKillCreature();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	const auto * hero    = findHeroAt(s.heroPos);
	const auto * monster = dynamic_cast<const CGCreature *>(findObjectAt(s.secondHeroPos));
	const auto * seer    = expectAt<SeerHut>(s.questPos);
	ASSERT_NE(hero,    nullptr);
	ASSERT_NE(monster, nullptr);

	EXPECT_FALSE(seer->getQuest().checkQuest(hero))
		<< "target still alive, kill-quest should not be satisfied";

	markObjectDestroyed(PlayerColor(0), monster->id);

	EXPECT_TRUE(seer->getQuest().checkQuest(hero))
		<< "target marked destroyed, kill-quest should be satisfied";
}

TEST_F(QuestSeerTest, KillHero_satisfiedAfterHeroDefeated)
{
	auto s = seerKillHero();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	const auto * visitor = findHeroAt(s.heroPos);
	const auto * target  = findHeroAt(s.secondHeroPos);
	const auto * seer    = expectAt<SeerHut>(s.questPos);
	ASSERT_NE(visitor, nullptr);
	ASSERT_NE(target,  nullptr);

	EXPECT_FALSE(seer->getQuest().checkQuest(visitor));

	markObjectDestroyed(PlayerColor(0), target->id);

	EXPECT_TRUE(seer->getQuest().checkQuest(visitor));
}

// ---- visit-flow tests ---------------------------------------------------

TEST_F(QuestSeerTest, FirstVisit_emitsAddQuest)
{
	auto s = seerHero();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * tyris = findHeroAt(s.secondHeroPos);
	auto * seer  = findObjectAt(s.questPos);
	ASSERT_NE(tyris, nullptr);
	ASSERT_NE(seer,  nullptr);

	visit(tyris, seer);

	EXPECT_EQ(gameEvents().addedQuests.size(), 1u);
}

TEST_F(QuestSeerTest, RepeatVisit_failedRequirements_showsNextVisitText)
{
	// When the requirements still aren't met, a re-visit shows a new dialog
	// but does not re-add the quest to the log.
	auto s = seerHero();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * christian = findHeroAt(s.heroPos);
	auto * seer      = findObjectAt(s.questPos);
	ASSERT_NE(christian, nullptr);
	ASSERT_NE(seer,      nullptr);

	visit(christian, seer);
	const size_t addQuestsAfterFirst = gameEvents().addedQuests.size();
	const size_t windowsAfterFirst   = gameEvents().infoWindows.size();
	EXPECT_EQ(addQuestsAfterFirst, 1u);
	EXPECT_GE(windowsAfterFirst,   1u);

	visit(christian, seer);
	EXPECT_EQ(gameEvents().addedQuests.size(), addQuestsAfterFirst)
		<< "second failed visit must not re-emit AddQuest";
	EXPECT_GT(gameEvents().infoWindows.size(), windowsAfterFirst)
		<< "second failed visit should produce its own next-visit info dialog";
}

TEST_F(QuestSeerTest, GrantsRewardOnAcceptance)
{
	// Accepting a "give me your hero" reward pays the visiting hero the
	// promised XP.
	auto s = seerHero();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * tyris = findHeroAt(s.secondHeroPos);
	auto * seer  = findObjectAt(s.questPos);
	ASSERT_NE(tyris, nullptr);
	ASSERT_NE(seer,  nullptr);

	const auto xpBefore = tyris->exp;
	visit(tyris, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(tyris, /*select reward 0*/ 1);

	EXPECT_GE(tyris->exp, xpBefore + 500)
		<< "seer hut reward of 500 XP should have been granted to the visiting hero";
}

TEST_F(QuestSeerTest, CompletedOneShot_subsequentVisitShowsEmptyText)
{
	// Once a seer is completed, re-visiting only shows the "nothing more for
	// you" message — no quest log entry, no prompt.
	auto s = seerHero();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * tyris = findHeroAt(s.secondHeroPos);
	auto * seer  = findObjectAt(s.questPos);
	ASSERT_NE(tyris, nullptr);
	ASSERT_NE(seer,  nullptr);

	visit(tyris, seer);
	answerDialog(tyris, 1);

	// Snapshot after completion, then re-visit.
	const size_t addQuestsBefore     = gameEvents().addedQuests.size();
	const size_t blockingsBefore     = gameEvents().blockingDialogs.size();
	const size_t windowsBefore       = gameEvents().infoWindows.size();

	visit(tyris, seer);

	EXPECT_EQ(gameEvents().addedQuests.size(),     addQuestsBefore);
	EXPECT_EQ(gameEvents().blockingDialogs.size(), blockingsBefore);
	EXPECT_GT(gameEvents().infoWindows.size(),     windowsBefore);
}

TEST_F(QuestSeerTest, BringResources_takesResources)
{
	// Accepting a "bring 5000 gold + 5 wood" quest deducts exactly those
	// amounts from the player's treasury.
	auto s = seerResources();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));
	grantResources(PlayerColor(0), GameResID(GameResID::GOLD), 7000);
	grantResources(PlayerColor(0), GameResID(GameResID::WOOD),   10);

	auto & playerRes = gameState()->players.at(PlayerColor(0)).resources;
	const int goldBefore = playerRes[GameResID::GOLD];
	const int woodBefore = playerRes[GameResID::WOOD];

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);

	visit(hero, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	EXPECT_EQ(goldBefore - playerRes[GameResID::GOLD], 5000);
	EXPECT_EQ(woodBefore - playerRes[GameResID::WOOD],    5);
}

TEST_F(QuestSeerTest, BringArmy_takesCreatures_keepsExtras)
{
	// A "bring 5 Griffins" quest deducts exactly 5 Griffins and leaves other
	// stacks (Royal Griffins) untouched.
	auto s = seerArmy();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);

	// Pre-condition: garrison wired correctly (defends against regressions
	// in TinyH3MBuilder::heroGarrison).
	ASSERT_EQ(hero->getStackCount(SlotID(0)), 10);
	ASSERT_EQ(hero->getStackCount(SlotID(1)),  5);

	visit(hero, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	EXPECT_EQ(hero->getStackCount(SlotID(0)), 5) << "5 of 10 Griffins should remain";
	EXPECT_EQ(hero->getStackCount(SlotID(1)), 5) << "Royal Griffin stack must be untouched";
}

TEST_F(QuestSeerTest, BringArtifact_completesAndTakesArtifact)
{
	// Handing over a backpack artifact strips it from the hero.
	auto s = seerArtifact();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);

	ASSERT_TRUE(hero->hasArt(kArtifactSash)) << "scenario must place the sash in the backpack";

	visit(hero, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	EXPECT_FALSE(hero->hasArt(kArtifactSash))
		<< "quest should have stripped the Ambassadors' Sash from the hero";
}

TEST_F(QuestSeerTest, BringArtifactAndScroll_namesAndTakesBoth)
{
	const int3 heroPos(5, 5, 0);
	const int3 seerPos(10, 10, 0);

	TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
	builder.hotaVersion(5)
		.playerActive(PlayerColor(0))
		.randomTown(int3(2, 2, 0), PlayerColor(0))
		.hero(heroPos, kHeroChristian, PlayerColor(0))
		.seerHut(seerPos,
			TinyH3M::TinyH3MBuilder::missionArtifacts({kArtifactSash}, {SpellID(SpellID::MAGIC_ARROW)}),
			TinyH3M::TinyH3MBuilder::rewardExperience(1000));
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(builder)));

	auto * hero = findHeroAt(heroPos);
	auto * seer = expectAt<SeerHut>(seerPos);
	ASSERT_NE(hero, nullptr);

	gameState()->giveHeroArtifact(hero, kArtifactSash);
	gameState()->giveHeroArtifact(hero, ArtifactID::SPELL_SCROLL, SpellID::FIREBALL);
	visit(hero, seer);
	ASSERT_TRUE(gameEvents().blockingDialogs.empty()) << "scroll with another spell must not be accepted";
	ASSERT_EQ(gameEvents().infoWindows.size(), 1u);
	const std::string text = gameEvents().infoWindows.back().text.toString(LIBRARY->staticTexts());
	EXPECT_NE(text.find("Ambassador's Sash and Scroll of Magic Arrow"), std::string::npos) << text;
	EXPECT_EQ(gameEvents().infoWindows.back().components.size(), 2u);

	gameState()->giveHeroArtifact(hero, ArtifactID::SPELL_SCROLL, SpellID::MAGIC_ARROW);
	visit(hero, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	EXPECT_FALSE(hero->hasArt(kArtifactSash));
	EXPECT_FALSE(hero->hasScroll(SpellID::MAGIC_ARROW, false));
	EXPECT_TRUE(hero->hasScroll(SpellID::FIREBALL, false)) << "only the requested scroll is taken";
}

TEST_F(QuestSeerTest, BringArtifact_componentOfAssemblyInBackpack_disassembles)
{
	// Carrying the assembly in the backpack, a hero can hand the requested
	// component to the seer: the assembly is disassembled and the component taken.
	auto s = seerArtifactAssembledInBackpack();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);

	ASSERT_TRUE(hero->hasArt(kArtifactAngelicAlly)) << "Angelic Alliance must be carried pre-visit";

	visit(hero, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	EXPECT_FALSE(hero->hasArt(kArtifactAngelicAlly))
		<< "Angelic Alliance should have been disassembled";
	EXPECT_FALSE(hero->hasArt(kArtifactHelm))
		<< "Helm of Heavenly Enlightenment (the demanded component) should be taken";
}

TEST_F(QuestSeerTest, BringArtifact_componentOfAssemblyEquipped_disassembles)
{
	// Same as above but the assembly is worn rather than carried in the backpack.
	// Equivalent player intent — the seer asks for a component the hero possesses.
	auto s = seerArtifactAssembledEquipped();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);

	ASSERT_TRUE(hero->hasArt(kArtifactAngelicAlly)) << "Angelic Alliance must be equipped pre-visit";

	visit(hero, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	EXPECT_FALSE(hero->hasArt(kArtifactAngelicAlly))
		<< "Angelic Alliance should have been disassembled";
	EXPECT_FALSE(hero->hasArt(kArtifactHelm))
		<< "Helm of Heavenly Enlightenment (the demanded component) should be taken";
}

TEST_F(QuestSeerTest, FullArmyRemoval_h3BugSetting_enabledAllowsArmyEmpty)
{
	// With the H3-bug setting on, a seer is allowed to take a hero's last
	// stack, leaving the hero army-less (matches original H3 behaviour).
	overrideSettingBeforeInit(EGameSettings::MAP_OBJECTS_H3_BUG_QUEST_TAKES_ENTIRE_ARMY, true);
	auto s = seerEmptyArmyToggle();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);
	ASSERT_EQ(hero->getStackCount(SlotID(0)), 1);

	visit(hero, seer);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	EXPECT_FALSE(hero->hasStackAtSlot(SlotID(0)))
		<< "with H3-bug setting enabled, the seer should take the only stack";
}

TEST_F(QuestSeerTest, FullArmyRemoval_disabled_keepsHeroWithOneStack)
{
	// With the H3-bug setting off, a hero always keeps at least one stack
	// when handing over creatures.
	auto s = seerEmptyArmyToggle();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);

	visit(hero, seer);
	if(!gameEvents().blockingDialogs.empty())
		answerDialog(hero, 1);

	EXPECT_TRUE(hero->hasStackAtSlot(SlotID(0)))
		<< "without the H3-bug setting the hero must keep at least one stack";
}

TEST_F(QuestSeerTest, FullArmyRemoval_zeroCreatureRewardKeepsHeroWithOneStack)
{
	// A reward of 0 units gives nothing, so it must not let the seer take the last stack
	auto s = seerZeroCreatureReward();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero = findHeroAt(s.heroPos);
	auto * seer = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(seer, nullptr);

	visit(hero, seer);
	if(!gameEvents().blockingDialogs.empty())
		answerDialog(hero, 1);

	EXPECT_EQ(hero->getStackCount(SlotID(0)), 1);
}

TEST_F(QuestSeerTest, Timeout_expiresOnLastDay)
{
	// A quest with a lastDay=7 deadline becomes inaccessible after day 7
	// passes — the seer no longer accepts visits.
	auto s = seerTimeout();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));
	grantResources(PlayerColor(0), GameResID(GameResID::WOOD), 5);

	auto * seer = expectAt<SeerHut>(s.questPos);
	EXPECT_EQ(seer->getQuest().lastDay, 7);
	EXPECT_FALSE(seer->getQuest().isCompleted);

	advanceDays(10);
	GameRandomizer randomizer(*gameState());
	seer->newTurn(gameEvents(), randomizer);

	// After the deadline the seer is inaccessible: a visit yields only the
	// empty-seer info dialog, with no quest log entry and no reward prompt.
	auto * hero = findHeroAt(s.heroPos);
	ASSERT_NE(hero, nullptr);
	const size_t addQuestsBefore = gameEvents().addedQuests.size();
	visit(hero, seer);
	EXPECT_EQ(gameEvents().addedQuests.size(), addQuestsBefore)
		<< "expired seer must not register a quest log entry";
	EXPECT_TRUE(gameEvents().blockingDialogs.empty())
		<< "expired seer must not offer its reward";
}

TEST_F(QuestSeerTest, Timeout_showsCustomTimeoutMessage)
{
	auto s = seerTimeout();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * seer = expectAt<SeerHut>(s.questPos);
	seer->getQuest().timeoutTextID = "core.genrltxt.1";

	advanceDays(10);
	GameRandomizer randomizer(*gameState());
	seer->newTurn(gameEvents(), randomizer);

	visit(findHeroAt(s.heroPos), seer);
	ASSERT_FALSE(gameEvents().infoWindows.empty());
	EXPECT_EQ(gameEvents().infoWindows.back().text.toString(LIBRARY->staticTexts()), LIBRARY->generaltexth->translate("core.genrltxt.1"));
}

TEST_F(QuestSeerTest, ManaReward_exceedsFullManaPool)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::SOD);
	builder
		.playerActive(PlayerColor(0))
		.hero({5, 5, 0}, HeroTypeID(6), PlayerColor(0))
		.seerHut({10, 10, 0}, TinyH3M::TinyH3MBuilder::missionLevel(1), TinyH3M::TinyH3MBuilder::rewardMana(25));
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(builder)));

	auto * hero = findHeroAt({5, 5, 0});
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(hero->mana, hero->manaLimit()) << "scenario assumes a hero with full mana";

	visit(hero, findObjectAt({10, 10, 0}));
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, 1);

	ASSERT_FALSE(gameEvents().manaPointsSet.empty());
	EXPECT_EQ(gameEvents().manaPointsSet.back().second, hero->manaLimit() + 25);
}

TEST_F(QuestSeerTest, HeroClass_textListsAcceptedClasses)
{
	TinyH3M::TinyH3MBuilder builder(EMapFormat::HOTA);
	builder
		.hotaVersion(3)
		.playerActive(PlayerColor(0))
		.hero({5, 5, 0}, HeroTypeID(6), PlayerColor(0)) // Christian, a knight
		.seerHut({10, 10, 0}, TinyH3M::TinyH3MBuilder::missionHeroClass({HeroClassID(1), HeroClassID(2)}), TinyH3M::TinyH3MBuilder::rewardExperience(100));
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(builder)));

	visit(findHeroAt({5, 5, 0}), findObjectAt({10, 10, 0}));
	ASSERT_FALSE(gameEvents().infoWindows.empty());
	const std::string text = gameEvents().infoWindows.back().text.toString(LIBRARY->staticTexts());

	const std::string expected = HeroClassID(1).toEntity(LIBRARY)->getNameTranslated()
		+ LIBRARY->generaltexth->translate("vcmi.list.or")
		+ HeroClassID(2).toEntity(LIBRARY)->getNameTranslated();
	EXPECT_NE(text.find(expected), std::string::npos) << text;
	EXPECT_EQ(text.find("%s"), std::string::npos) << text;
}

TEST_F(QuestSeerTest, Level_questlogTextNamesRequiredLevel)
{
	auto s = seerLevel();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	MetaString text;
	expectAt<SeerHut>(s.questPos2)->getQuest().getQuestlogText(gameState().get(), text, false);
	const std::string log = text.toString(LIBRARY->staticTexts());

	// the seer to visit is the second placeholder, left for the quest log window to fill
	EXPECT_EQ(log.find("level %s"), std::string::npos) << log;
	EXPECT_NE(log.find("10"), std::string::npos) << log;
}
