/*
 * MapScriptTest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "../mock/TinyMapGameTest.h"
#include "../mock/mock_IGameEventCallback.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/GameLibrary.h"
#include "../../lib/mapObjects/CGCreature.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/CGPandoraBox.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/Quest.h"
#include "../../lib/mapObjects/army/CStackInstance.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/networkPacks/PacksForClient.h"

#include <vcmi/scripting/MapEventDispatcher.h>
#include <vcmi/scripting/Service.h>

namespace
{
const PlayerColor PLAYER = PlayerColor(0);

/// A map script whose init binds the handler `onVisit` to every Pandora's Box on the map,
/// discovering them by iterating the map objects and matching their instance-name prefix.
constexpr auto ATTACH_SCRIPT = R"lua(
local Map = {}

function Map:init(setup)
	for _, object in ipairs(setup:objects()) do
		if object:getInstanceName():sub(1, 10) == "pandoraBox" then
			setup:attachEventScript("onVisit", object:getInstanceName())
		end
	end
end

function Map:onVisit(game, server, object, hero)
end

return Map
)lua";

/// init that attaches to a name that does not exist - attachEventScript throws, init fails, but the
/// game must still load and no handler is bound.
constexpr auto BAD_NAME_SCRIPT = R"lua(
local Map = {}
function Map:init(setup)
	setup:attachEventScript("onVisit", "doesNotExist")
end
return Map
)lua";

/// Handler that pauses on a yes/no question: the branch grants gold (100 on yes, 5 on no), and a
/// sibling statement after the question grants 1 gem. The gem grant proves the sibling runs only
/// after the player answers - i.e. the blocking action really paused the coroutine.
constexpr auto QUESTION_SCRIPT = R"lua(
local Map = {}

function Map:init(setup)
	for _, object in ipairs(setup:objects()) do
		if object:getInstanceName():sub(1, 10) == "pandoraBox" then
			setup:attachEventScript("onVisit", object:getInstanceName())
		end
	end
end

function Map:onVisit(game, server, object, hero)
	local player = hero:getOwner()
	server:showQuestion{
		text = {append = {"question"}},
		mode = 1,
		components = {},
		onYes = function() server:giveResource(player, LIBRARY:getResourceByName("gold"), 100) end,
		onNo  = function() server:giveResource(player, LIBRARY:getResourceByName("gold"), 5) end,
	}
	server:giveResource(player, LIBRARY:getResourceByName("gems"), 1) -- sibling after the question; must run only after the answer
end

return Map
)lua";

/// Handler that fights the visited pandora: startBattle replaces the box's garrison with 10 pikemen and
/// pauses; the post-combat resource grant must wait until the battle resolves.
constexpr auto COMBAT_SCRIPT = R"lua(
local Map = {}

function Map:init(setup)
	for _, object in ipairs(setup:objects()) do
		if object:getInstanceName():sub(1, 10) == "pandoraBox" then
			setup:attachEventScript("onVisit", object:getInstanceName())
		end
	end
end

function Map:onVisit(game, server, object, hero)
	local player = hero:getOwner()
	server:startBattle(hero, {
		{10, "core:pikeman"}, {0, ""}, {0, ""}, {0, ""}, {0, ""}, {0, ""}, {0, ""}
	})
	server:giveResource(player, LIBRARY:getResourceByName("gold"), 777) -- post-combat; must not run until the battle resolves
end

return Map
)lua";

/// questEvents handler for a HOTA_SCRIPTED seer hut. Mirrors what the registerQuest helper (added to
/// the converter's helpersPrelude) does, but calls the primitives directly so the test doesn't depend
/// on the converter's generated text: first visit shows the proposal and marks/logs the quest, a
/// repeat visit shows progression instead.
constexpr auto SEER_HUT_QUEST_SCRIPT = R"lua(
local Map = {}

function Map:questEvents_7(game, server, object, hero)
	local player = hero:getOwner()
	if game:wasQuestProposed(object, player) then
		server:showMessage(player, {append = {"progression"}}, {})
	else
		server:markQuestProposed(object, player)
		server:addToQuestLog(object, player)
		server:showMessage(player, {append = {"proposal"}}, {})
	end
end

return Map
)lua";

/// questEvents handler that sets the hint of the quest together with an icon.
constexpr auto SEER_HUT_HINT_SCRIPT = R"lua(
local Map = {}

function Map:questEvents_7(game, server, object, hero)
	server:setQuestHint(object, {append = {"hint"}}, {{type = ENUM.ComponentType.artifact, subType = 7}})
end

return Map
)lua";

/// questEvents handler that immediately finishes the quest.
constexpr auto SEER_HUT_FINISH_SCRIPT = R"lua(
local Map = {}

function Map:questEvents_7(game, server, object, hero)
	server:finishQuestOrRemoveObject(object)
end

return Map
)lua";

/// Object-identity predicates. Each handler is fired with the object of interest as `object`, so the
/// object's own instance name feeds the predicate - exercising getObjectByName resolution end to end.
/// Grants 100 gold on the true branch, 5 on the false branch (gems for the difficulty check).
constexpr auto PREDICATE_SCRIPT = R"lua(
local Map = {}

-- ids are taken at game start, while every object can still be found by its name
function Map:init(setup)
	for _, object in ipairs(setup:objects()) do
		local name = object:getInstanceName()
		setup:setMapVariable("id." .. name, setup:getObjectId(name))
	end
end

function Map:checkOwnsTown(game, server, object, hero)
	local player = hero:getOwner()
	local town = game:getObjectByName(object:getInstanceName())
	local owns = town ~= nil and town:getOwner() == player
	server:giveResource(player, LIBRARY:getResourceByName("gold"), owns and 100 or 5)
end

function Map:checkDefeatedMonster(game, server, object, hero)
	local player = hero:getOwner()
	local killed = game:playerDestroyedObjectById(player, game:getMapVariable("id." .. game:getMapVariable("monsterName")))
	server:giveResource(player, LIBRARY:getResourceByName("gold"), killed and 100 or 5)
end

return Map
)lua";

/// Question between two images with an exit option: 100 gold for the second image, 5 on exit.
constexpr auto SELECTION_SCRIPT = R"lua(
local Map = {}

function Map:onVisit(game, server, object, hero)
	local player = hero:getOwner()
	local gold = LIBRARY:getResourceByName("gold")
	server:showQuestion{
		text = {append = {"question"}},
		selection = true,
		components = game:getMapVariable("images"),
		onYes = function() server:giveResource(player, gold, 1) end,
		onNo = function() server:giveResource(player, gold, 100) end,
		onCancel = function() server:giveResource(player, gold, 5) end,
	}
end

return Map
)lua";

/// Spell/movement-point grants in each of the three modes. Fired with the hero as `object`.
constexpr auto GRANT_POINTS_SCRIPT = R"lua(
local Map = {}

function Map:grantPoints(game, server, object, hero)
	server:grantSpellPoints(hero, 5, 0)      -- add
	server:grantSpellPoints(hero, 3, 2)      -- set
	server:grantMovementPoints(hero, 100, 0) -- add
end

return Map
)lua";

/// Message components as written by the HotA converter, plus one with an invalid spell that must be rejected.
constexpr auto COMPONENTS_SCRIPT = R"lua(
local Map = {}

function Map:validComponents(game, server, object, hero)
	server:showMessage(hero:getOwner(), {append = {"valid"}}, {
		{type = ENUM.ComponentType.resource, subType = 6, value = -200},
		{type = ENUM.ComponentType.spellScroll, subType = 9},
		{type = ENUM.ComponentType.building, subType = 9, faction = 0},
	})
end

function Map:invalidComponent(game, server, object, hero)
	server:showMessage(hero:getOwner(), {append = {"invalid"}}, {{type = ENUM.ComponentType.spell, subType = -1}})
end

return Map
)lua";

/// Grants 5 angels from an object visit and from a town event. The gold granted after them shows
/// whether the script paused on a garrison window.
constexpr auto GRANT_CREATURES_SCRIPT = R"lua(
local Map = {}

function Map:onVisit(game, server, object, hero)
	server:grantCreatures(hero, LIBRARY:getCreatureByName("core:angel"), 5)
	server:giveResource(hero:getOwner(), LIBRARY:getResourceByName("gold"), 777)
end

function Map:questEvents_7(game, server, object, hero)
	server:grantCreatures(hero, LIBRARY:getCreatureByName("core:angel"), 5)
	server:giveResource(hero:getOwner(), LIBRARY:getResourceByName("gold"), 777)
end

function Map:townEvent(game, server, town)
	local hero = town:getVisitingHero() or town:getGarrisonHero()
	if hero then server:grantCreatures(hero, LIBRARY:getCreatureByName("core:angel"), 5) end
	server:giveResource(town:getOwner(), LIBRARY:getResourceByName("gold"), 777)
end

return Map
)lua";

/// Seven different creatures, so that no new creature fits into the army.
const std::vector<std::pair<CreatureID, uint16_t>> FULL_ARMY = {
	{CreatureID(0), 1}, {CreatureID(2), 1}, {CreatureID(4), 1}, {CreatureID(6), 1},
	{CreatureID(8), 1}, {CreatureID(10), 1}, {CreatureID(14), 1}
};

/// townEvents handler that grows the tier-0 hire pool of the town it runs on.
constexpr auto HIRE_SCRIPT = R"lua(
local Map = {}

function Map:hire(game, server, town)
	server:grantCreaturesToHire(town, 0, 7)
end

return Map
)lua";

/// Takes one Magic Arrow scroll. Gives gems equal to number of remaining ones, and gold if other scrolls are not affected.
constexpr auto SCROLLS_SCRIPT = R"lua(
local Map = {}

function Map:onVisit(game, server, object, hero)
	local arrow = LIBRARY:getSpellByName("core:magicArrow")
	local fireball = LIBRARY:getSpellByName("core:fireball")
	local slow = LIBRARY:getSpellByName("core:slow")

	server:takeScroll(hero, arrow)
	server:takeScroll(hero, slow) -- hero has no such scroll

	if hero:ownedScrolls(fireball) == 1 and hero:ownedScrolls(slow) == 0 then
		server:giveResource(hero:getOwner(), LIBRARY:getResourceByName("gold"), 100)
	end
	server:giveResource(hero:getOwner(), LIBRARY:getResourceByName("gems"), hero:ownedScrolls(arrow))
end

return Map
)lua";
}

class MapScriptTest : public TinyMapGameTest
{
public:
	/// Minimal playable map every test starts from: one active player with a hero, plus the script.
	/// Tests add the object under test on top.
	static TinyH3M::TinyH3MBuilder baseMap(EMapFormat format, const std::string & script)
	{
		TinyH3M::TinyH3MBuilder builder(format);
		builder
			.size(36, false)
			.playerActive(PLAYER)
			.hero({5, 5, 0}, HeroTypeID(0), PLAYER)
			.withScript(script);
		return builder;
	}

	int gold() const { return gameState()->players.at(PLAYER).resources[GameResID::GOLD]; }
	int gems() const { return gameState()->players.at(PLAYER).resources[GameResID::GEMS]; }

protected:
	void onMapStarted() override { gameEventCallback->setGameInfoCallback(gameState().get()); }

	std::shared_ptr<GameEventCallbackMock> gameEventCallback = std::make_shared<GameEventCallbackMock>(this);
};

TEST_F(MapScriptTest, initBindsHandlerToPandoraByInstanceName)
{
	auto builder = baseMap(EMapFormat::SOD, ATTACH_SCRIPT);
	builder.pandora({10, 10, 0});

	startWithMap(builder);

	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	ASSERT_NE(pandora, nullptr) << "the built map has no Pandora's Box";
	EXPECT_EQ(pandora->heroVisitScriptHandler, "onVisit")
		<< "init should have bound onVisit to the pandora via attachEventScript";
}

TEST_F(MapScriptTest, attachToUnknownObjectLeavesGameLoadable)
{
	auto builder = baseMap(EMapFormat::SOD, BAD_NAME_SCRIPT);
	builder.pandora({10, 10, 0});

	startWithMap(builder);

	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	ASSERT_NE(pandora, nullptr);
	EXPECT_TRUE(pandora->heroVisitScriptHandler.empty())
		<< "a failed attach must not bind any handler";
}

TEST_F(MapScriptTest, showQuestionPausesUntilAnswered)
{
	auto builder = baseMap(EMapFormat::SOD, QUESTION_SCRIPT);
	builder.pandora({10, 10, 0});

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	ASSERT_NE(dispatcher, nullptr);
	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(pandora, nullptr);
	ASSERT_NE(hero, nullptr);

	const int baseGold = gold();
	const int baseGems = gems();

	// Firing the handler must pause on the question: a dialog is shown and nothing after it has run.
	auto handle = dispatcher->onObjectVisit(*gameEventCallback, "onVisit", pandora, hero);
	ASSERT_TRUE(handle.has_value()) << "the handler must pause on showQuestion";
	EXPECT_EQ(gameEventCallback->blockingDialogs.size(), 1u) << "the question dialog must be shown";
	EXPECT_EQ(gold(), baseGold) << "no branch may run before the answer";
	EXPECT_EQ(gems(), baseGems) << "the sibling after showQuestion must not run before the answer";

	// Answering yes runs the onYes branch and then the sibling statement, in that order.
	bool finished = dispatcher->resumeCoroutine(*gameEventCallback, *handle, 1);
	EXPECT_TRUE(finished) << "the coroutine finishes once the reward is granted";
	EXPECT_EQ(gold(), baseGold + 100) << "onYes must grant 100 gold";
	EXPECT_EQ(gems(), baseGems + 1) << "the sibling after showQuestion must run after the answer";
}

TEST_F(MapScriptTest, startBattleReplacesGarrisonAndPauses)
{
	auto builder = baseMap(EMapFormat::SOD, COMBAT_SCRIPT);
	builder.pandora({10, 10, 0});

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(pandora, nullptr);
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(pandora->stacksCount(), 0) << "the built pandora starts with no army";

	const int baseGold = gold();

	auto handle = dispatcher->onObjectVisit(*gameEventCallback, "onVisit", pandora, hero);
	ASSERT_TRUE(handle.has_value()) << "startBattle must pause the script";

	// The event army replaced the (empty) garrison, and the post-combat grant has not run yet.
	ASSERT_EQ(pandora->stacksCount(), 1) << "the event army must be placed into the pandora";
	ASSERT_NE(pandora->getCreature(SlotID(0)), nullptr);
	EXPECT_EQ(pandora->getCreature(SlotID(0))->getJsonKey(), "core:pikeman") << "the event creature must be placed";
	EXPECT_EQ(pandora->getStackCount(SlotID(0)), 10);
	EXPECT_EQ(gold(), baseGold) << "the post-combat grant must wait for the battle to resolve";
}

TEST_F(MapScriptTest, seerHutScriptedQuestTracksProposalThenProgression)
{
	auto builder = baseMap(EMapFormat::HOTA, SEER_HUT_QUEST_SCRIPT);
	builder.seerHut({10, 10, 0}, TinyH3M::TinyH3MBuilder::missionScripted(7));

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	SeerHut * hut = findFirst<SeerHut>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(hut, nullptr);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(hut->getActiveQuest(), nullptr) << "the built quest must classify as HOTA_SCRIPTED";
	EXPECT_EQ(hut->getActiveQuest()->missionKind, EQuestMission::HOTA_SCRIPTED);
	EXPECT_FALSE(hut->getActiveQuest()->isKnownTo(PLAYER));

	// First visit: not yet proposed -> proposal branch, marks the quest known and logs it.
	auto handle = dispatcher->onObjectVisit(*gameEventCallback, "questEvents_7", hut, hero);
	EXPECT_FALSE(handle.has_value()) << "this handler never blocks";
	EXPECT_TRUE(hut->getActiveQuest()->isKnownTo(PLAYER)) << "markQuestProposed must record the visit";
	EXPECT_EQ(gameState()->players.at(PLAYER).quests.size(), 1u) << "addToQuestLog must add exactly one entry";
	ASSERT_EQ(gameEventCallback->infoWindows.size(), 1u);

	// Repeat visit: already proposed -> progression branch, no duplicate log entry.
	dispatcher->onObjectVisit(*gameEventCallback, "questEvents_7", hut, hero);
	EXPECT_EQ(gameState()->players.at(PLAYER).quests.size(), 1u) << "a repeat visit must not add a duplicate quest log entry";
	ASSERT_EQ(gameEventCallback->infoWindows.size(), 2u);
}

TEST_F(MapScriptTest, finishQuestOrRemoveObjectEmptiesSeerHutWithoutRemovingIt)
{
	auto builder = baseMap(EMapFormat::HOTA, SEER_HUT_FINISH_SCRIPT);
	builder.seerHut({10, 10, 0}, TinyH3M::TinyH3MBuilder::missionScripted(7));

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	SeerHut * hut = findFirst<SeerHut>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(hut, nullptr);
	ASSERT_NE(hero, nullptr);
	ASSERT_NE(hut->getActiveQuest(), nullptr);

	dispatcher->onObjectVisit(*gameEventCallback, "questEvents_7", hut, hero);

	EXPECT_EQ(hut->getActiveQuest(), nullptr) << "finishQuestOrRemoveObject must empty a seer hut's quest, not remove the hut";
	EXPECT_EQ(findFirst<SeerHut>(), hut) << "the seer hut object itself must remain on the map";
}

TEST_F(MapScriptTest, playerOwnsTownResolvesObjectByName)
{
	auto builder = baseMap(EMapFormat::SOD, PREDICATE_SCRIPT);
	builder.randomTown({10, 10, 0}, PLAYER);

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGTownInstance * town = findFirst<CGTownInstance>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(town, nullptr) << "the built map has no town";
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(town->getOwner(), PLAYER);

	const int baseGold = gold();
	dispatcher->onObjectVisit(*gameEventCallback, "checkOwnsTown", town, hero);
	EXPECT_EQ(gold(), baseGold + 100) << "playerOwnsTown must resolve the town by name and see PLAYER owns it";
}

TEST_F(MapScriptTest, playerDefeatedMonsterReadsDestroyedObjects)
{
	auto builder = baseMap(EMapFormat::SOD, PREDICATE_SCRIPT);
	builder.monster({10, 10, 0}, CreatureID(0), 10);

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGObjectInstance * monster = findFirst<CGCreature>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(monster, nullptr) << "the built map has no monster";
	ASSERT_NE(hero, nullptr);

	const int baseGold = gold();

	gameState()->getMap().getScriptVariables().set(ModScope::scopeMap(), "monsterName", JsonNode(monster->instanceName));

	// Not defeated yet -> false branch grants 5 gold.
	dispatcher->onObjectVisit(*gameEventCallback, "checkDefeatedMonster", hero, hero);
	EXPECT_EQ(gold(), baseGold + 5) << "an undefeated monster must read as not-defeated";

	// Defeat removes the monster from the map, together with its name
	RemoveObject removal(monster->id, PLAYER);
	gameState()->apply(removal);
	dispatcher->onObjectVisit(*gameEventCallback, "checkDefeatedMonster", hero, hero);
	EXPECT_EQ(gold(), baseGold + 5 + 100) << "a monster removed by the player must read as defeated";
}

TEST_F(MapScriptTest, selectionQuestionCanBeCancelled)
{
	auto builder = baseMap(EMapFormat::SOD, SELECTION_SCRIPT);
	builder.pandora({10, 10, 0});
	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(pandora, nullptr);
	ASSERT_NE(hero, nullptr);
	const int baseGold = gold();

	JsonNode image;
	image["type"].Integer() = static_cast<int>(ComponentType::EXPERIENCE);
	image["value"].Integer() = 100;
	JsonNode images;
	images.Vector() = {image, image};
	gameState()->getMap().getScriptVariables().set(ModScope::scopeMap(), "images", images);

	auto handle = dispatcher->onObjectVisit(*gameEventCallback, "onVisit", pandora, hero);
	ASSERT_TRUE(handle.has_value());
	ASSERT_EQ(gameEventCallback->blockingDialogs.size(), 1u);
	EXPECT_TRUE(gameEventCallback->blockingDialogs.back().selection());
	EXPECT_TRUE(gameEventCallback->blockingDialogs.back().cancel());
	dispatcher->resumeCoroutine(*gameEventCallback, *handle, 0);
	EXPECT_EQ(gold(), baseGold + 5) << "cancelling must run the exit branch";

	handle = dispatcher->onObjectVisit(*gameEventCallback, "onVisit", pandora, hero);
	ASSERT_TRUE(handle.has_value());
	dispatcher->resumeCoroutine(*gameEventCallback, *handle, 2);
	EXPECT_EQ(gold(), baseGold + 5 + 100) << "picking the second image must run the second branch";
}

TEST_F(MapScriptTest, grantPointsRespectMode)
{
	auto builder = baseMap(EMapFormat::SOD, GRANT_POINTS_SCRIPT);

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(hero, nullptr);

	const int baseMana = hero->mana;
	const int baseMove = hero->movementPointsRemaining();

	dispatcher->onObjectVisit(*gameEventCallback, "grantPoints", hero, hero);

	ASSERT_EQ(gameEventCallback->manaPointsSet.size(), 2u);
	EXPECT_EQ(gameEventCallback->manaPointsSet[0].second, baseMana + 5) << "mode 0 adds to the current mana";
	EXPECT_EQ(gameEventCallback->manaPointsSet[1].second, 3)            << "mode 2 sets the total directly";
	ASSERT_EQ(gameEventCallback->movePointsSet.size(), 1u);
	EXPECT_EQ(gameEventCallback->movePointsSet[0].second, baseMove + 100) << "mode 0 adds to the current movement";
}

TEST_F(MapScriptTest, grantCreaturesToHireChangesTownPool)
{
	auto builder = baseMap(EMapFormat::SOD, HIRE_SCRIPT);
	builder.randomTown({10, 10, 0}, PLAYER);

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGTownInstance * town = findFirst<CGTownInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(town, nullptr);
	ASSERT_FALSE(town->creatures.empty());

	const int base = town->creatures[0].first;

	dispatcher->onTownTurnStart(*gameEventCallback, "hire", town);

	EXPECT_EQ(town->creatures[0].first, base + 7) << "grantCreaturesToHire adds to the town's tier-0 pool";
}

TEST_F(MapScriptTest, showMessageBuildsComponentsAndRejectsInvalidOnes)
{
	auto builder = baseMap(EMapFormat::SOD, COMPONENTS_SCRIPT);

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(hero, nullptr);

	dispatcher->onObjectVisit(*gameEventCallback, "validComponents", hero, hero);
	ASSERT_EQ(gameEventCallback->infoWindows.size(), 1u);
	const auto & components = gameEventCallback->infoWindows[0].components;
	ASSERT_EQ(components.size(), 3u);
	EXPECT_EQ(components[0].type, ComponentType::RESOURCE);
	EXPECT_EQ(components[0].subType.as<GameResID>(), GameResID::GOLD);
	EXPECT_EQ(components[0].value, -200);
	EXPECT_EQ(components[1].type, ComponentType::SPELL_SCROLL);
	EXPECT_EQ(components[1].subType.as<SpellID>(), SpellID(9));
	EXPECT_EQ(components[2].type, ComponentType::BUILDING);
	EXPECT_EQ(components[2].subType.as<BuildingTypeUniqueID>(), BuildingTypeUniqueID(FactionID::CASTLE, BuildingID::CASTLE));

	dispatcher->onObjectVisit(*gameEventCallback, "invalidComponent", hero, hero);
	EXPECT_EQ(gameEventCallback->infoWindows.size(), 1u) << "a component no client can show must not be sent";
}

TEST_F(MapScriptTest, scriptedQuestHintCarriesComponentsToTheQuestLog)
{
	auto builder = baseMap(EMapFormat::HOTA, SEER_HUT_HINT_SCRIPT);
	builder.seerHut({10, 10, 0}, TinyH3M::TinyH3MBuilder::missionScripted(7));

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	SeerHut * hut = findFirst<SeerHut>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(hut, nullptr);

	dispatcher->onObjectVisit(*gameEventCallback, "questEvents_7", hut, hero);
	ASSERT_EQ(gameEventCallback->questHintComponents.size(), 1u);
	EXPECT_EQ(gameEventCallback->questHintComponents[0].type, ComponentType::ARTIFACT);
	EXPECT_EQ(gameEventCallback->questHintComponents[0].subType.as<ArtifactID>(), ArtifactID(7));

	// the quest log takes the icons of a scripted quest from its hint
	hut->getQuest().scriptHintComponents = gameEventCallback->questHintComponents;
	MetaString text;
	std::vector<Component> components;
	hut->getActiveQuest()->getVisitText(gameState().get(), text, components, true);
	ASSERT_EQ(components.size(), 1u);
	EXPECT_EQ(components[0].subType.as<ArtifactID>(), ArtifactID(7));
}

namespace
{
bool hasAngels(const CArmedInstance & army, TQuantity count)
{
	for(const auto & slot : army.Slots())
		if(slot.second->getCreature()->getJsonKey() == "core:angel")
			return slot.second->getCount() == count;
	return false;
}

/// Moves the hero onto the entrance of the town; map tiles are not updated, so the hero can not move afterwards.
void placeHeroInTown(CGHeroInstance & hero, CGTownInstance & town)
{
	hero.setAnchorPos(hero.convertFromVisitablePos(town.visitablePos()));
}
}

TEST_F(MapScriptTest, scrollsAreDistinguishedBySpell)
{
	auto builder = baseMap(EMapFormat::SOD, SCROLLS_SCRIPT);
	builder.pandora({10, 10, 0});

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(pandora, nullptr);
	ASSERT_NE(hero, nullptr);

	const int baseGold = gold();
	const int baseGems = gems();
	for(const SpellID spell : {SpellID::FIREBALL, SpellID::MAGIC_ARROW, SpellID::MAGIC_ARROW})
		gameState()->giveHeroArtifact(hero, ArtifactID::SPELL_SCROLL, spell);

	dispatcher->onObjectVisit(*gameEventCallback, "onVisit", pandora, hero);

	EXPECT_EQ(gold(), baseGold + 100);
	EXPECT_EQ(gems(), baseGems + 1) << "one of two scrolls with the same spell is taken";
}

TEST_F(MapScriptTest, grantCreaturesJoinsArmyWithRoom)
{
	auto builder = baseMap(EMapFormat::SOD, GRANT_CREATURES_SCRIPT);
	builder.pandora({10, 10, 0});

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(pandora, nullptr);
	ASSERT_NE(hero, nullptr);

	const int baseGold = gold();
	auto handle = dispatcher->onObjectVisit(*gameEventCallback, "onVisit", pandora, hero);

	EXPECT_FALSE(handle.has_value()) << "creatures that fit must not pause the script";
	EXPECT_TRUE(hasAngels(*hero, 5));
	EXPECT_TRUE(gameEventCallback->garrisonDialogs.empty());
	EXPECT_EQ(gold(), baseGold + 777);
}

TEST_F(MapScriptTest, grantCreaturesToFullArmyWaitsInPandoraWhileGarrisonWindowIsOpen)
{
	auto builder = baseMap(EMapFormat::SOD, GRANT_CREATURES_SCRIPT);
	builder.heroGarrison(FULL_ARMY);
	builder.pandora({10, 10, 0});

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGPandoraBox * pandora = findFirst<CGPandoraBox>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(pandora, nullptr);
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(hero->stacksCount(), GameConstants::ARMY_SIZE);

	const int baseGold = gold();
	auto handle = dispatcher->onObjectVisit(*gameEventCallback, "onVisit", pandora, hero);

	ASSERT_TRUE(handle.has_value()) << "the script must wait for the garrison window";
	ASSERT_EQ(gameEventCallback->garrisonDialogs.size(), 1u);
	EXPECT_EQ(gameEventCallback->garrisonDialogs[0].first, pandora->id);
	EXPECT_EQ(gameEventCallback->garrisonDialogs[0].second, hero->id);
	EXPECT_TRUE(hasAngels(*pandora, 5)) << "the creatures must wait in the box";
	EXPECT_EQ(gold(), baseGold);

	EXPECT_TRUE(dispatcher->resumeCoroutine(*gameEventCallback, *handle, std::nullopt));
	EXPECT_EQ(pandora->stacksCount(), 0) << "creatures left in the box must be removed";
	EXPECT_EQ(gold(), baseGold + 777);
}

TEST_F(MapScriptTest, grantCreaturesToFullArmyLeavesNoGuardsInSeerHut)
{
	auto builder = baseMap(EMapFormat::HOTA, GRANT_CREATURES_SCRIPT);
	builder.heroGarrison(FULL_ARMY);
	builder.seerHut({10, 10, 0}, TinyH3M::TinyH3MBuilder::missionScripted(7));

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	SeerHut * hut = findFirst<SeerHut>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(hut, nullptr);
	ASSERT_NE(hero, nullptr);

	auto handle = dispatcher->onObjectVisit(*gameEventCallback, "questEvents_7", hut, hero);

	ASSERT_TRUE(handle.has_value()) << "the script must wait for the garrison window";
	ASSERT_EQ(gameEventCallback->garrisonDialogs.size(), 1u);
	EXPECT_EQ(gameEventCallback->garrisonDialogs[0].first, hut->id);
	EXPECT_TRUE(hasAngels(*hut, 5));

	EXPECT_TRUE(dispatcher->resumeCoroutine(*gameEventCallback, *handle, std::nullopt));
	EXPECT_EQ(hut->stacksCount(), 0) << "creatures left in the hut must not become its guards";
}

TEST_F(MapScriptTest, grantCreaturesToFullVisitingHeroMovesThemToTownGarrison)
{
	auto builder = baseMap(EMapFormat::SOD, GRANT_CREATURES_SCRIPT);
	builder.heroGarrison(FULL_ARMY);
	builder.randomTown({10, 10, 0}, PLAYER);

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGTownInstance * town = findFirst<CGTownInstance>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(town, nullptr);
	ASSERT_NE(hero, nullptr);
	ASSERT_EQ(town->stacksCount(), 0);
	placeHeroInTown(*hero, *town);
	town->setVisitingHero(hero);

	const int baseGold = gold();
	auto handle = dispatcher->onTownTurnStart(*gameEventCallback, "townEvent", town);

	ASSERT_TRUE(handle.has_value()) << "the script must wait for the garrison window";
	ASSERT_EQ(gameEventCallback->garrisonDialogs.size(), 1u);
	EXPECT_EQ(gameEventCallback->garrisonDialogs[0].first, town->id);
	EXPECT_EQ(gameEventCallback->garrisonDialogs[0].second, hero->id);
	EXPECT_TRUE(hasAngels(*town, 5));

	EXPECT_TRUE(dispatcher->resumeCoroutine(*gameEventCallback, *handle, std::nullopt));
	EXPECT_TRUE(hasAngels(*town, 5)) << "creatures left in the town garrison stay there";
	EXPECT_EQ(gold(), baseGold + 777);
}

TEST_F(MapScriptTest, grantCreaturesToFullGarrisonHeroIsSkipped)
{
	auto builder = baseMap(EMapFormat::SOD, GRANT_CREATURES_SCRIPT);
	builder.heroGarrison(FULL_ARMY);
	builder.randomTown({10, 10, 0}, PLAYER);

	startWithMap(builder);

	auto * dispatcher = gameState()->getMapEventDispatcher();
	CGTownInstance * town = findFirst<CGTownInstance>();
	CGHeroInstance * hero = findFirst<CGHeroInstance>();
	ASSERT_NE(dispatcher, nullptr);
	ASSERT_NE(town, nullptr);
	ASSERT_NE(hero, nullptr);
	placeHeroInTown(*hero, *town);
	town->setGarrisonedHero(hero);

	const int baseGold = gold();
	auto handle = dispatcher->onTownTurnStart(*gameEventCallback, "townEvent", town);

	EXPECT_FALSE(handle.has_value()) << "without a place for the creatures the script must not wait";
	EXPECT_TRUE(gameEventCallback->garrisonDialogs.empty());
	EXPECT_EQ(town->stacksCount(), 0) << "a town with a garrison hero has no army of its own";
	EXPECT_EQ(gold(), baseGold + 777);
}
