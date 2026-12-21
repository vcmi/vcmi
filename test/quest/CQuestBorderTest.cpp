/*
 * CQuestBorderTest.cpp, part of VCMI engine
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
#include "../../lib/GameLibrary.h"
#include "../../lib/texts/CGeneralTextHandler.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/pathfinder/CGPathNode.h"

// The H3 key-and-gate puzzle as seen by the player: keymaster tents grant
// access, border gates block until the right colour is held, border guards
// can be torn down on demand.

using namespace QuestScenarios;

class QuestBorderTest : public QuestTest {};

TEST_F(QuestBorderTest, BorderGate_BeforeKeymaster_passableForFalse)
{
	// A border gate is impassable until the player has visited the matching
	// keymaster.
	auto s = questBorderGate();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	const auto * gate = findObjectAt(s.questPos2);
	ASSERT_NE(gate, nullptr);
	EXPECT_FALSE(gate->passableFor(PlayerColor(0)));
}

TEST_F(QuestBorderTest, BorderGate_AfterKeymaster_passableForTrue)
{
	// Once a hero visits the matching keymaster, the border gate of that
	// colour becomes passable for the player.
	auto s = questBorderGate();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero       = findHeroAt(s.heroPos);
	auto * keymaster  = findObjectAt(s.questPos);
	auto * gate       = findObjectAt(s.questPos2);
	ASSERT_NE(hero,      nullptr);
	ASSERT_NE(keymaster, nullptr);
	ASSERT_NE(gate,      nullptr);

	ASSERT_FALSE(gate->passableFor(PlayerColor(0)));

	visit(hero, keymaster);

	EXPECT_TRUE(gate->passableFor(PlayerColor(0)))
		<< "after visiting the matching keymaster, the gate should be passable for red";
}

TEST_F(QuestBorderTest, BorderGate_AfterKeymaster_pathfinderRoutesThroughUnvisitedGate)
{
	// Unlike other quest gates, a border gate does not stop the hero on first
	// encounter - the keymaster tent already told the player what it asks for.
	auto s = questBorderGate();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero      = findHeroAt(s.heroPos);
	auto * keymaster = findObjectAt(s.questPos);
	auto * gate      = findObjectAt(s.questPos2);
	ASSERT_NE(hero,      nullptr);
	ASSERT_NE(keymaster, nullptr);
	ASSERT_NE(gate,      nullptr);

	EXPECT_EQ(pathActionAt(hero, gate->visitablePos()), EPathNodeAction::BLOCKING_VISIT)
		<< "without the key the gate is a dead end";

	visit(hero, keymaster);

	EXPECT_EQ(pathActionAt(hero, gate->visitablePos()), EPathNodeAction::VISIT)
		<< "with the key the hero is routed through a gate not visited before";
}

TEST_F(QuestBorderTest, BorderGate_NeverRemoved)
{
	// A border gate stays on the map after being unlocked — heroes walk
	// through it but it never disappears (unlike a border guard).
	auto s = questBorderGate();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero      = findHeroAt(s.heroPos);
	auto * keymaster = findObjectAt(s.questPos);
	ASSERT_NE(hero,      nullptr);
	ASSERT_NE(keymaster, nullptr);

	visit(hero, keymaster);

	// Gate still exists at its anchor position after the keymaster visit.
	EXPECT_NE(findObjectAt(s.questPos2), nullptr);
}

TEST_F(QuestBorderTest, Keymaster_FirstVisit_marksColorVisited)
{
	// Visiting a keymaster tent grants the visiting player the matching key
	// (recorded in the per-player "visited keymasters" set).
	auto s = questBorderGate();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero      = findHeroAt(s.heroPos);
	auto * keymaster = findObjectAt(s.questPos);
	ASSERT_NE(hero,      nullptr);
	ASSERT_NE(keymaster, nullptr);

	const auto * tent = dynamic_cast<const KeymasterTent *>(keymaster);
	ASSERT_NE(tent, nullptr);

	EXPECT_FALSE(tent->wasVisited(PlayerColor(0)));

	visit(hero, keymaster);

	EXPECT_TRUE(tent->wasVisited(PlayerColor(0)));
}

TEST_F(QuestBorderTest, Keymaster_FirstVisit_doesNotEmitAddQuest)
{
	// Keymaster tents don't show up in the player's quest log — they pop a
	// "you found the tent" message and that's it.
	auto s = questKeymasterTent();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero      = findHeroAt(s.heroPos);
	auto * keymaster = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(keymaster, nullptr);

	ASSERT_TRUE(gameEvents().addedQuests.empty()) << "preconditions";

	visit(hero, keymaster);

	EXPECT_TRUE(gameEvents().addedQuests.empty())
		<< "keymaster visit unexpectedly emitted " << gameEvents().addedQuests.size()
		<< " AddQuest packet(s)";
	// And the visit still rendered the standard first-visit message:
	EXPECT_FALSE(gameEvents().infoWindows.empty());
}

TEST_F(QuestBorderTest, Keymaster_SecondVisit_showsAlreadyVisitedText)
{
	// Re-visiting a keymaster shows a distinct "you've already been here"
	// message rather than the original discovery message.
	auto s = questKeymasterTent();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero      = findHeroAt(s.heroPos);
	auto * keymaster = findObjectAt(s.questPos);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(keymaster, nullptr);

	visit(hero, keymaster);
	const size_t windowsAfterFirst = gameEvents().infoWindows.size();
	ASSERT_GE(windowsAfterFirst, 1u);

	visit(hero, keymaster);
	EXPECT_GT(gameEvents().infoWindows.size(), windowsAfterFirst)
		<< "second visit should produce its own already-visited dialog";
}

TEST_F(QuestBorderTest, BorderGuard_BeforeKeymaster_blocksAndEmitsAddQuest)
{
	// Visiting a border guard before having its key adds the quest to the
	// player's log and tells them what they need, but doesn't offer to remove
	// the guard.
	auto s = questBorderGuard();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero        = findHeroAt(s.heroPos);
	auto * borderGuard = findObjectAt(s.questPos2);
	ASSERT_NE(hero,        nullptr);
	ASSERT_NE(borderGuard, nullptr);

	visit(hero, borderGuard);

	EXPECT_EQ(gameEvents().addedQuests.size(), 1u);
	EXPECT_FALSE(gameEvents().infoWindows.empty());
	EXPECT_TRUE(gameEvents().blockingDialogs.empty())
		<< "border guard should not prompt for removal before the keymaster has been visited";
}

TEST_F(QuestBorderTest, BorderGuard_AfterKeymaster_promptsRemovalDialog)
{
	// Once the player has the matching key, visiting the border guard pops
	// a "tear it down?" prompt.
	auto s = questBorderGuard();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero        = findHeroAt(s.heroPos);
	auto * keymaster   = findObjectAt(s.questPos);
	auto * borderGuard = findObjectAt(s.questPos2);
	ASSERT_NE(hero,        nullptr);
	ASSERT_NE(keymaster,   nullptr);
	ASSERT_NE(borderGuard, nullptr);

	visit(hero, keymaster);
	// Drop everything queued by the keymaster visit so the assertion is
	// scoped to the border-guard interaction.
	gameEvents().infoWindows.clear();

	visit(hero, borderGuard);

	EXPECT_EQ(gameEvents().blockingDialogs.size(), 1u)
		<< "border guard should prompt the player whether to demolish";
	EXPECT_TRUE(gameEvents().infoWindows.empty())
		<< "a guard visited with the key must not first say that the key is missing";
}

TEST_F(QuestBorderTest, BorderGuard_HoverShowsColorAndKeyStatus)
{
	auto s = questBorderGuard();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero        = findHeroAt(s.heroPos);
	auto * keymaster   = findObjectAt(s.questPos);
	auto * borderGuard = findObjectAt(s.questPos2);
	ASSERT_NE(hero,        nullptr);
	ASSERT_NE(keymaster,   nullptr);
	ASSERT_NE(borderGuard, nullptr);

	const auto * texts = LIBRARY->staticTexts();
	const std::string color = LIBRARY->generaltexth->translate("core.tentcolr", borderGuard->subID.getNum());
	const std::string name = borderGuard->getObjectName().toString(texts);
	EXPECT_EQ(name.rfind(color + " ", 0), 0u) << name;

	const std::string notVisited = LIBRARY->generaltexth->translate("core.genrltxt", 353);
	const std::string visited = LIBRARY->generaltexth->translate("core.genrltxt", 352);
	EXPECT_EQ(borderGuard->getHoverText(PlayerColor(0)).toString(texts), name + "\n" + notVisited);

	visit(hero, keymaster);
	EXPECT_EQ(borderGuard->getHoverText(PlayerColor(0)).toString(texts), name + "\n" + visited);
}

TEST_F(QuestBorderTest, BorderGuard_AnsweredYes_removesObject)
{
	// Answering "yes" to the tear-it-down prompt removes the border guard
	// from the map.
	auto s = questBorderGuard();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero        = findHeroAt(s.heroPos);
	auto * keymaster   = findObjectAt(s.questPos);
	auto * borderGuard = findObjectAt(s.questPos2);
	ASSERT_NE(hero,        nullptr);
	ASSERT_NE(keymaster,   nullptr);
	ASSERT_NE(borderGuard, nullptr);

	visit(hero, keymaster);
	visit(hero, borderGuard);

	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, /*yes*/ 1);

	EXPECT_EQ(findObjectAt(s.questPos2), nullptr)
		<< "border guard should be removed from the map after a positive answer";
}

TEST_F(QuestBorderTest, BorderGuard_TwoSiblingsSameColor_emitOnlyOneAddQuest)
{
	// Two border guards of the same colour share a single quest-log entry, so
	// visiting both registers only one AddQuest.
	auto s = borderGuardTwoSiblings();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero   = findHeroAt(s.heroPos);
	auto * guardA = findObjectAt(s.questPos);
	auto * guardB = findObjectAt(s.questPos2);
	ASSERT_NE(hero,   nullptr);
	ASSERT_NE(guardA, nullptr);
	ASSERT_NE(guardB, nullptr);

	visit(hero, guardA);
	visit(hero, guardB);

	EXPECT_EQ(gameEvents().addedQuests.size(), 1u)
		<< "same-colour border guards must share one quest-log entry";
}

TEST_F(QuestBorderTest, BorderGuard_TypeQuestNotTiedToInstance)
{
	// The shared entry is a keymaster-colour type quest, not a pointer to a specific
	// guard, so destroying the guard that was visited leaves the entry intact.
	auto s = borderGuardTwoSiblings();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero   = findHeroAt(s.heroPos);
	auto * guardA = findObjectAt(s.questPos);
	auto * guardB = findObjectAt(s.questPos2);
	ASSERT_NE(hero,   nullptr);
	ASSERT_NE(guardA, nullptr);
	ASSERT_NE(guardB, nullptr);

	visit(hero, guardA); // registers the shared colour entry

	gameEvents().removeObject(guardA, PlayerColor(0));

	const auto & quests = gameState()->players.at(PlayerColor(0)).quests;
	ASSERT_EQ(quests.size(), 1u) << "the shared colour entry must survive the guard's removal";
	EXPECT_FALSE(quests.front().hasObjectInstance())
		<< "a border entry is a colour type quest, not bound to a map object";
	EXPECT_NE(quests.front().getQuest(gameState().get()), nullptr)
		<< "the type quest still resolves after the visited instance is gone";
}

TEST_F(QuestBorderTest, BorderGuard_TypeQuestSurvivesAllSiblingsDestroyed)
{
	// A keymaster colour type quest is independent of any instance, so it persists
	// even once every border of that colour has been removed.
	auto s = borderGuardTwoSiblings();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero   = findHeroAt(s.heroPos);
	auto * guardA = findObjectAt(s.questPos);
	auto * guardB = findObjectAt(s.questPos2);
	ASSERT_NE(hero,   nullptr);
	ASSERT_NE(guardA, nullptr);
	ASSERT_NE(guardB, nullptr);

	visit(hero, guardA);
	gameEvents().removeObject(guardA, PlayerColor(0));
	gameEvents().removeObject(guardB, PlayerColor(0)); // last sibling destroyed

	EXPECT_EQ(gameState()->players.at(PlayerColor(0)).quests.size(), 1u)
		<< "a keymaster colour type quest persists with no border instances left";
}

/// Puts a border guard or gate into the state a 1.7 save loads it into, then restores its quest
static void reloadAsLegacy(CGObjectInstance * object)
{
	auto * source = dynamic_cast<QuestSource *>(object);
	ASSERT_NE(source, nullptr);
	source->allQuestsEditor() = { std::make_shared<Quest>() };
	source->configuration = {};
	source->restoreLegacyKeyGuardQuest();
}

TEST_F(QuestBorderTest, LegacyBorderGuard_canBeRemovedAfterKeymaster)
{
	auto s = questBorderGuard();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero        = findHeroAt(s.heroPos);
	auto * keymaster   = findObjectAt(s.questPos);
	auto * borderGuard = findObjectAt(s.questPos2);
	ASSERT_NE(hero,        nullptr);
	ASSERT_NE(keymaster,   nullptr);
	ASSERT_NE(borderGuard, nullptr);
	ASSERT_NO_FATAL_FAILURE(reloadAsLegacy(borderGuard));

	visit(hero, borderGuard);
	ASSERT_EQ(gameEvents().infoWindows.size(), 1u);
	EXPECT_FALSE(gameEvents().infoWindows.front().text.empty()) << "visit without the key must explain what is missing";
	EXPECT_TRUE(gameEvents().blockingDialogs.empty());

	visit(hero, keymaster);
	visit(hero, borderGuard);
	ASSERT_EQ(gameEvents().blockingDialogs.size(), 1u);
	answerDialog(hero, /*yes*/ 1);

	EXPECT_EQ(findObjectAt(s.questPos2), nullptr);
}

TEST_F(QuestBorderTest, LegacyBorderGate_isKeymasterQuest)
{
	auto s = questBorderGate();
	ASSERT_NO_FATAL_FAILURE(startWithMap(std::move(s.builder)));

	auto * hero      = findHeroAt(s.heroPos);
	auto * keymaster = findObjectAt(s.questPos);
	auto * gate      = findObjectAt(s.questPos2);
	ASSERT_NE(hero,      nullptr);
	ASSERT_NE(keymaster, nullptr);
	ASSERT_NE(gate,      nullptr);
	ASSERT_NO_FATAL_FAILURE(reloadAsLegacy(gate));

	const Quest * quest = gate->asQuestSource()->getActiveQuest();
	ASSERT_NE(quest, nullptr);
	EXPECT_EQ(quest->missionKind, EQuestMission::KEYMASTER);
	EXPECT_FALSE(quest->firstVisitText.empty()) << "visit without the key must explain what is missing";

	visit(hero, keymaster);
	EXPECT_TRUE(gate->passableFor(PlayerColor(0)));
	EXPECT_EQ(pathActionAt(hero, gate->visitablePos()), EPathNodeAction::VISIT)
		<< "with the key the hero is routed through a gate not visited before";
}
