/*
 * Quest.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "Quest.h"

#include <vcmi/spells/Spell.h>

#include "../CSoundBase.h"
#include "../texts/CGeneralTextHandler.h"
#include "CGCreature.h"
#include "../IGameSettings.h"
#include "../callback/IGameInfoCallback.h"
#include "../callback/IGameEventCallback.h"
#include "../callback/IGameRandomizer.h"
#include "../entities/artifact/CArtifact.h"
#include "../entities/hero/CHeroClass.h"
#include "../entities/hero/CHeroHandler.h"
#include "../entities/ResourceTypeHandler.h"
#include "../mapObjectConstructors/AObjectTypeHandler.h"
#include "../mapObjectConstructors/CObjectClassesHandler.h"
#include "../serializer/JsonSerializeFormat.h"
#include "../spells/CSpellHandler.h"
#include "../GameConstants.h"
#include "../constants/StringConstants.h"
#include "../CPlayerState.h"
#include "../CSkillHandler.h"
#include "../mapping/CMap.h"
#include "../StartInfo.h"
#include "CGHeroInstance.h"
#include "../modding/ModScope.h"
#include "../modding/ModUtility.h"
#include "../networkPacks/PacksForClient.h"
#include "../serializer/ESerializationVersion.h"

#include <vstd/RNG.h>

static MetaString visitedTxt(const bool visited)
{
	int id = visited ? 352 : 353;
	MetaString result;
	result.appendLocalString(EMetaText::GENERAL_TXT, id);
	return result;
}

namespace
{
struct MissionKindEntry
{
	EQuestMission kind;
	std::string name;
	bool (*matches)(const Quest &); // null = never auto-classified (default / parse-only)
};

// Mapping limiter shape <-> EQuestMission <-> text key.
// Ordered by classification priority: when several predicates match, the LAST wins
// (matching the legacy cascade, keymaster lowest .. gameDifficulty highest).
const std::array<MissionKindEntry, 16> missionKinds = {{
	{ EQuestMission::NONE,                   "empty",          nullptr },
	{ EQuestMission::HOTA_MULTI_PLACEHOLDER, "hotaINVALID",    nullptr }, // only used for h3m parsing
	{ EQuestMission::HOTA_SCRIPTED,          "scripted",       [](const Quest & q){ return !q.scriptHandler.empty(); } },
	{ EQuestMission::KEYMASTER,              "keymaster",      [](const Quest & q){ return !q.mission.requiredKeys.empty(); } },
	{ EQuestMission::LEVEL,                  "heroLevel",      [](const Quest & q){ return q.mission.heroLevel > 0; } },
	{ EQuestMission::PRIMARY_SKILL,          "primarySkill",   [](const Quest & q){ return std::any_of(q.mission.primary.begin(), q.mission.primary.end(), [](si32 s){ return s != 0; }); } },
	{ EQuestMission::KILL_HERO,              "killHero",       [](const Quest & q){ return !q.mission.destroyedObjects.empty() && !q.heroNameTextID.empty(); } },
	{ EQuestMission::KILL_CREATURE,          "killCreature",   [](const Quest & q){ return !q.mission.destroyedObjects.empty() && q.stackToKill != CreatureID::NONE; } },
	{ EQuestMission::ARTIFACT,               "bringArt",       [](const Quest & q){ return !q.mission.artifacts.empty() || !q.mission.scrolls.empty(); } },
	{ EQuestMission::ARMY,                   "bringCreature",  [](const Quest & q){ return !q.mission.creatures.empty(); } },
	{ EQuestMission::RESOURCES,              "bringResources", [](const Quest & q){ return q.mission.resources.nonZero(); } },
	{ EQuestMission::HERO,                   "bringHero",      [](const Quest & q){ return !q.mission.heroes.empty(); } },
	{ EQuestMission::PLAYER,                 "bringPlayer",    [](const Quest & q){ return !q.mission.players.empty(); } },
	{ EQuestMission::HOTA_REACH_DATE,        "reachDate",      [](const Quest & q){ return q.mission.daysPassed > 0; } },
	{ EQuestMission::HOTA_HERO_CLASS,        "heroClass",      [](const Quest & q){ return !q.mission.heroClasses.empty(); } },
	{ EQuestMission::HOTA_GAME_DIFFICULTY,   "gameDifficulty", [](const Quest & q){ return !q.mission.allowedDifficulties.allowsAll(); } },
}};
}

const std::string & Quest::missionName(EQuestMission mission)
{
	for(const auto & entry : missionKinds)
		if(entry.kind == mission)
			return entry.name;
	return missionKinds[0].name; // "empty"
}

const std::string & Quest::missionState(int state)
{
	static const std::array<std::string, 5> states = {
		"receive",
		"visit",
		"complete",
		"hover",
		"description",
	};

	if(state >= 0 && static_cast<size_t>(state) < states.size())
		return states[state];
	return states[0];
}

bool Quest::checkMissionArmy(const Quest * q, const CCreatureSet * army)
{
	return army->hasUnits(q->mission.creatures, true);
}

bool Quest::checkQuest(const CGHeroInstance * h) const
{
	return mission.heroAllowed(h);
}

void Quest::takeRequirements(IGameEventCallback & gameEvents, const CGHeroInstance *h, bool allowFullArmyRemoval) const
{
	// FIXME: this should be part of 'reward', and not hacking into limiter state that should only limit access to such reward

	for(auto & elem : mission.artifacts)
	{
		// hero does not have such artifact alone, but he might have it as part of assembled artifact
		if(!h->hasArt(elem))
		{
			const auto * assembly = h->getCombinedArtWithPart(elem);
			if (assembly)
			{
				DisassembledArtifact da;
				da.al = ArtifactLocation(h->id, h->getArtPos(assembly));
				gameEvents.sendAndApply(da);
			}
		}

		if(h->hasArt(elem))
			gameEvents.removeArtifact(ArtifactLocation(h->id, h->getArtPos(elem, false)));
		else
			logGlobal->error("Failed to find artifact %s in inventory of hero %s", elem.toEntity(LIBRARY)->getJsonKey(), h->getHeroTypeID());
	}

	for(const auto & spell : mission.scrolls)
	{
		if(h->hasScroll(spell, false))
			gameEvents.removeArtifact(ArtifactLocation(h->id, h->getScrollPos(spell, false)));
		else
			logGlobal->error("Failed to find scroll with spell %s in inventory of hero %s", spell.toEntity(LIBRARY)->getJsonKey(), h->getHeroTypeID());
	}

	gameEvents.takeCreatures(h->id, mission.creatures, allowFullArmyRemoval);
	gameEvents.giveResources(h->getOwner(), -mission.resources);
}

void Quest::addTextReplacements(const IGameInfoCallback * cb, MetaString & text, std::vector<Component> & components) const
{
	if(mission.heroLevel > 0)
		text.replaceNumber(mission.heroLevel);
	
	if(mission.heroExperience > 0)
		text.replaceNumber(mission.heroExperience);
	
	{ //primary skills
		MetaString loot;
		for(int i = 0; i < 4; ++i)
		{
			if(mission.primary[i])
			{
				loot.appendRawString("%d %s");
				loot.replaceNumber(mission.primary[i]);
				loot.replaceTextID("core.priskill", i);
			}
		}
		
		for(auto & skill : mission.secondary)
		{
			loot.appendTextID(LIBRARY->skillh->getById(skill.first)->getNameTextID());
		}
		
		for(auto & spell : mission.spells)
		{
			loot.appendTextID(LIBRARY->spellh->getById(spell)->getNameTextID());
		}
		
		if(!loot.empty())
			text.replaceRawString(loot.buildList(LIBRARY->staticTexts()));
	}
	
	if(missionKind == EQuestMission::KILL_HERO)
	{
		components.emplace_back(ComponentType::HERO_PORTRAIT, heroPortrait);
		addKillTargetReplacements(text);
	}

	if(missionKind == EQuestMission::KILL_CREATURE)
	{
		components.emplace_back(ComponentType::CREATURE, stackToKill);
		addKillTargetReplacements(text);
	}
	
	if(!mission.heroes.empty())
		text.replaceTextID(heroNameTextID.empty() ? LIBRARY->heroh->getById(mission.heroes.front())->getNameTextID() : heroNameTextID);
	
	if(!mission.artifacts.empty() || !mission.scrolls.empty())
	{
		MetaString loot;
		for(const auto & elem : mission.artifacts)
		{
			loot.appendRawString("%s");
			loot.replaceName(elem);
		}
		for(const auto & spell : mission.scrolls)
		{
			loot.appendTextID("vcmi.artifact.spellScroll");
			loot.replaceName(spell);
		}
		text.replaceRawString(loot.buildList(LIBRARY->staticTexts()));
	}
	
	if(!mission.creatures.empty())
	{
		MetaString loot;
		for(const auto & elem : mission.creatures)
		{
			loot.appendRawString("%s");
			loot.replaceName(elem);
		}
		text.replaceRawString(loot.buildList(LIBRARY->staticTexts()));
	}
	
	if(mission.resources.nonZero())
	{
		MetaString loot;
		for(auto i : LIBRARY->resourceTypeHandler->getAllObjects())
		{
			if(mission.resources[i])
			{
				loot.appendRawString("%d %s");
				loot.replaceNumber(mission.resources[i]);
				loot.replaceName(i);
			}
		}
		text.replaceRawString(loot.buildList(LIBRARY->staticTexts()));
	}
	
	if(!mission.players.empty())
	{
		MetaString loot;
		for(auto & p : mission.players)
			loot.appendName(p);
		
		text.replaceRawString(loot.buildList(LIBRARY->staticTexts(), "vcmi.list.or"));
	}

	if(!mission.heroClasses.empty())
	{
		MetaString loot;
		for(const auto & heroClass : mission.heroClasses)
			loot.appendTextID(heroClass.toEntity(LIBRARY)->getNameTextID());

		text.replaceRawString(loot.buildList(LIBRARY->staticTexts(), "vcmi.list.or"));
	}
	
	if(lastDay >= 0)
		text.replaceNumber(lastDay - cb->getCalendar().getCurrentDay());

	if(mission.daysPassed > 0)
	{
		// HotA "reach date" quest (e.g. timed quest gate): the text contains a string placeholder
		// that must be filled with the date on which the object becomes accessible.
		// Use the same date format as the adventure map date bar
		const auto calendar = cb->getCalendar(mission.daysPassed);

		text.replaceTextID("vcmi.adventureMap.dateFormat");
		text.replaceTokenTextID("%MONTH", "core.genrltxt.62");
		text.replaceTokenNumber("%MONTHNUMBER", calendar.getMonth());
		text.replaceTokenTextID("%WEEK", "core.genrltxt.63");
		text.replaceTokenNumber("%WEEKNUMBER", calendar.getWeek());
		text.replaceTokenTextID("%DAY", "core.genrltxt.64");
		text.replaceTokenNumber("%DAYNUMBER", calendar.getDayOfWeek());
	}
}

void Quest::getVisitText(const IGameInfoCallback * cb, MetaString &iwText, std::vector<Component> &components, bool firstVisit, const CGHeroInstance * h) const
{
	bool failRequirements = (h ? !checkQuest(h) : true);
	loadComponents(components, h);

	if(firstVisit)
		iwText.append(firstVisitText);
	else if(failRequirements)
		iwText.append(nextVisitText);
	
	if(lastDay >= 0)
		iwText.appendTextID("core.seerhut.time", textOption);
	
	addTextReplacements(cb, iwText, components);
}

void Quest::loadComponents(std::vector<Component> & components, const CGHeroInstance * h) const
{
	if(missionKind == EQuestMission::HOTA_SCRIPTED)
	{
		components.insert(components.end(), scriptHintComponents.begin(), scriptHintComponents.end());
		return;
	}

	mission.loadComponents(components, h);

	if(missionKind != EQuestMission::HERO || !heroPortrait.isValid())
		return;

	for(auto & component : components)
		if(component.type == ComponentType::HERO_PORTRAIT)
			component.subType = heroPortrait;
}

void Quest::getHoverText(const IGameInfoCallback * cb, MetaString &ms, bool onHover) const
{
	if(onHover)
		ms.appendRawString(" ");
	else
		ms.appendRawString("\n\n");

	if(missionKind == EQuestMission::HOTA_SCRIPTED)
		ms.append(scriptHintText);
	else
		ms.appendTextID(TextIdentifier("core", "seerhut", "quest", missionName(missionKind), missionState(3), textOption).get());

	std::vector<Component> components;
	addTextReplacements(cb, ms, components);
}


void Quest::getQuestlogText(const IGameInfoCallback * cb, MetaString &ms, bool onHover) const
{
	if(missionKind == EQuestMission::HOTA_SCRIPTED)
		ms.append(scriptHintText);
	else
		ms.appendTextID(TextIdentifier("core", "seerhut", "quest", missionName(missionKind), missionState(4), textOption).get());

	// unlike other level quest texts, H3 quest log expects the required level as %s
	if(missionKind == EQuestMission::LEVEL)
		ms.replaceRawString(std::to_string(mission.heroLevel));

	std::vector<Component> components;
	addTextReplacements(cb, ms, components);
}

void Quest::getCompletionText(const IGameInfoCallback * cb, MetaString &iwText) const
{
	iwText.append(completedText);
	
	std::vector<Component> components;
	addTextReplacements(cb, iwText, components);
}

void Quest::defineQuestName()
{
	missionKind = EQuestMission::NONE;
	for(const auto & entry : missionKinds)
		if(entry.matches && entry.matches(*this))
			missionKind = entry.kind;
}

bool Quest::isToll() const
{
	return mission.resources.nonZero() || !mission.artifacts.empty() || !mission.scrolls.empty() || !mission.creatures.empty();
}

void Quest::addKillTargetReplacements(MetaString &out) const
{
	if(!heroNameTextID.empty())
		out.replaceTextID(heroNameTextID);
	if(stackToKill != CreatureID::NONE)
	{
		out.replaceNamePlural(stackToKill);
		out.replaceTextID("core.arraytxt", 147 + stackDirection);
	}
}

void Quest::serializeJson(JsonSerializeFormat & handler)
{
	handler.serializeStruct("firstVisitText", firstVisitText);
	handler.serializeStruct("nextVisitText", nextVisitText);
	handler.serializeStruct("completedText", completedText);
	handler.serializeBool("repeatedQuest", repeatedQuest, false);

	handler.serializeInt("timeLimit", lastDay, -1);
	handler.serializeString("timeoutText", timeoutTextID);
	handler.serializeString("scriptHandler", scriptHandler);
	handler.serializeStruct("limiter", mission);
	if (handler.saving && reward)
	{
		handler.serializeStruct("reward", reward.value());
	}
	else if (!handler.saving && handler.getCurrent()["reward"].isStruct())
	{
		reward = Rewardable::VisitInfo();
		handler.serializeStruct("reward", reward.value());
	}

	// kill quests have a single target; kept as a scalar "killTarget" key for map
	// compatibility, but stored in the limiter as mission.destroyedObjects
	ObjectInstanceID killTarget = mission.destroyedObjects.empty() ? ObjectInstanceID::NONE : mission.destroyedObjects.front();
	handler.serializeInstance("killTarget", killTarget, ObjectInstanceID::NONE);
	if(!handler.saving && killTarget.hasValue())
		mission.destroyedObjects.push_back(killTarget);

	if(!handler.saving) //compatibility with legacy vmaps
	{
		std::string missionType = "None";
		handler.serializeString("missionType", missionType);
		if(missionType == "None")
			return;
		
		if(missionType == "Level")
			handler.serializeInt("heroLevel", mission.heroLevel);
		
		if(missionType == "PrimaryStat")
		{
			auto primarySkills = handler.enterStruct("primarySkills");
			mission.primary.resize(GameConstants::PRIMARY_SKILLS); // limiter without "primary" key leaves it empty
			for(int i = 0; i < GameConstants::PRIMARY_SKILLS; ++i)
				handler.serializeInt(NPrimarySkill::names[i], mission.primary[i], 0);
		}
		
		if(missionType == "Artifact")
			handler.serializeIdArray<ArtifactID>("artifacts", mission.artifacts);
		
		if(missionType == "Army")
		{
			auto a = handler.enterArray("creatures");
			a.serializeStruct(mission.creatures);
		}
		
		if(missionType == "Resources")
		{
			auto r = handler.enterStruct("resources");
			
			for(auto & idx : LIBRARY->resourceTypeHandler->getAllObjects())
				handler.serializeInt(idx.toResource()->getJsonKey(), mission.resources[idx], 0);
		}
		
		if(missionType == "Hero")
		{
			HeroTypeID temp;
			handler.serializeId("hero", temp, HeroTypeID::NONE);
			mission.heroes.emplace_back(temp);
		}
		
		if(missionType == "Player")
		{
			PlayerColor temp;
			handler.serializeId("player", temp, PlayerColor::NEUTRAL);
			mission.players.emplace_back(temp);
		}
	}

}

std::string QuestSource::getVisitScriptHandler() const
{
	const Quest * activeQuest = getActiveQuest();
	if(activeQuest && activeQuest->missionKind == EQuestMission::HOTA_SCRIPTED)
		return activeQuest->scriptHandler;

	return {};
}

bool QuestSource::checkQuest(const CGHeroInstance* h) const
{
	return getQuest().checkQuest(h);
}

Quest & QuestSource::addQuest()
{
	quests.push_back(std::make_shared<Quest>());
	return *quests.back();
}

void QuestSource::restoreLegacyKeyGuardQuest()
{
	// remove together with loading of pre-QUEST_REWORK saves
	static_assert(ESerializationVersion::MINIMAL < ESerializationVersion::QUEST_REWORK);

	const Quest * typeQuest = getObjectHandler().getTypeQuest();
	if(!typeQuest)
		throw std::runtime_error("Legacy border guard " + instanceName + " has no keymaster quest in its object type");

	// same setup as KeyGuardInstanceConstructor and initObj give a new guard or gate, minus the randomness
	quests = { std::make_shared<Quest>(*typeQuest) };
	currentQuestIndex = 0;
	Quest & quest = getQuest();
	if(quest.reward)
	{
		configuration.canRefuse = true;
		defineDefaultTexts(quest);
		quest.getCompletionText(cb, configuration.onSelect);
		syncActiveReward();
	}
	else
	{
		quest.textOption = 3; // first of the "the guards ..." variants a new gate picks from
		defineDefaultTexts(quest);
	}
}

bool QuestSource::isQuestExpired(const Quest & q) const
{
	return q.lastDay >= 0 && q.lastDay <= cb->getCalendar().getCurrentDay() - 1;
}

std::string QuestSource::getTimeoutTextID() const
{
	if(quests.empty())
		return {};

	const Quest & q = *quests.at(currentQuestIndex);
	if(q.isCompleted || !isQuestExpired(q))
		return {};
	return q.timeoutTextID;
}

bool QuestSource::isQuestAvailable(const Quest & q) const
{
	if(isQuestExpired(q))
		return false;
	if(!q.mission.allowedDifficulties.contains(cb->getStartInfo()->getDifficulty()))
		return false; // not offered on this difficulty
	if(!q.repeatedQuest && q.isCompleted)
		return false; // one-shot already done
	return true;
}

bool QuestSource::isEmpty() const
{
	return std::none_of(quests.begin(), quests.end(), [this](const auto & q){ return isQuestAvailable(*q); });
}

void QuestSource::selectInitialQuest()
{
	for(int i = 0; i < static_cast<int>(quests.size()); ++i)
		if(isQuestAvailable(*quests[i]))
		{
			currentQuestIndex = i;
			return;
		}
	currentQuestIndex = 0;
}

void QuestSource::advanceToNextQuest()
{
	int n = static_cast<int>(quests.size());
	for(int step = 1; step <= n; ++step)
	{
		int idx = (currentQuestIndex + step) % n;
		if(isQuestAvailable(*quests[idx]))
		{
			currentQuestIndex = idx;
			return;
		}
	}
	// nothing offerable: seer has no active quest, active index stays put
}

bool QuestSource::hasAnotherOfferableQuest() const
{
	for(int i = 0; i < static_cast<int>(quests.size()); ++i)
		if(i != currentQuestIndex && isQuestAvailable(*quests[i]))
			return true;
	return false;
}

void QuestSource::syncActiveReward()
{
	configuration.info.clear();
	if(isEmpty())
		return;

	if(getQuest().reward)
	{
		configuration.info.push_back(*getQuest().reward);
	}
	else
	{
		//empty visit info gives no reward, but allows to move to the next quest
		auto emptyReward = Rewardable::VisitInfo();
		emptyReward.visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
		configuration.info.push_back(emptyReward);
	}
	getQuest().getCompletionText(cb, configuration.info.back().message);
}

void QuestSource::getVisitText(MetaString &text, std::vector<Component> &components, bool FirstVisit, const CGHeroInstance * h) const
{
	getQuest().getVisitText(cb, text, components, FirstVisit, h);
}

QuestInfo QuestSource::getQuestIdentity() const
{
	// Border guards/gates gate on a keymaster key; all instances of one type+colour are a
	// single type-quest owned by their constructor. Every other source is per instance.
	if(!isEmpty() && !getQuest().mission.requiredKeys.empty())
		return QuestInfo(CompoundMapObjectID(ID.getNum(), subID.getNum()));
	return QuestInfo(id);
}

bool QuestSource::hasQuestInLog(PlayerColor player) const
{
	const QuestInfo identity = getQuestIdentity();
	if(const auto * ps = cb->tryGetPlayerState(player))
		for(const auto & qi : ps->quests)
			if(qi == identity)
				return true;
	return false;
}

bool QuestSource::isVisibleFor(PlayerColor player) const
{
	if(const auto * ps = cb->tryGetPlayerState(player))
	{
		const QuestInfo identity = getQuestIdentity();
		for(const auto & qi : ps->quests)
			if(qi == identity)
				return true;
	}

	return CGObjectInstance::isVisibleFor(player);
}

// Map a position into the seer-hut compass text slot (1-9), matching the
// core.arraytxt direction strings ("in the north", "in the north-east", …).
static int compassDirection(const int3 & pos, const int3 & mapSize)
{
	// thirds of the map: x/size < 1/3 and < 2/3, kept as integer comparisons
	if(3 * pos.x < mapSize.x) //north
		return 3 * pos.y < mapSize.y ? 8 : (3 * pos.y < 2 * mapSize.y ? 1 : 2);
	if(3 * pos.x < 2 * mapSize.x) //horizontal
		return 3 * pos.y < mapSize.y ? 7 : (3 * pos.y < 2 * mapSize.y ? 9 : 3);
	//south
	return 3 * pos.y < mapSize.y ? 6 : (3 * pos.y < 2 * mapSize.y ? 5 : 4);
}

void SeerHut::setObjToKill()
{
	for(const auto & qp : allQuests())
	{
		Quest & q = *qp;
		if(q.mission.destroyedObjects.empty())
			continue;

		const CGObjectInstance * target = cb->tryGetObj(q.mission.destroyedObjects.front());
		if(const auto * creature = dynamic_cast<const CGCreature *>(target))
		{
			q.stackToKill = creature->getCreatureID();
			assert(q.stackToKill != CreatureID::NONE);
			q.stackDirection = compassDirection(creature->visitablePos(), cb->getMapSize());
		}
		else if(const auto * hero = dynamic_cast<const CGHeroInstance *>(target))
		{
			q.heroNameTextID = hero->getNameTextID();
			q.heroPortrait = hero->getPortraitSource();
		}
	}
}

void QuestSource::resolveRequiredHero(const CMap & map)
{
	for(const auto & qp : allQuests())
	{
		Quest & q = *qp;
		// only a single required hero has a name and portrait slot to fill
		if(q.missionKind != EQuestMission::HERO || q.mission.heroes.size() != 1)
			continue;

		if(const auto * hero = map.getHero(q.mission.heroes.front()))
		{
			q.heroNameTextID = hero->getNameTextID();
			q.heroPortrait = hero->getPortraitSource();
		}
	}
}

void SeerHut::init(vstd::RNG & rand)
{
	if(seerNameTextID.empty())
		seerNameTextID = TextIdentifier("core.seerhut.names", rand.nextInt(GameConstants::SEER_HUT_NAMES - 1)).get();

	bool h3BugTakesArmy = cb->getSettings().getBoolean(EGameSettings::MAP_OBJECTS_H3_BUG_QUEST_TAKES_ENTIRE_ARMY);
	for(const auto & q : allQuests())
	{
		q->textOption = rand.nextInt(2);
		q->completedOption = rand.nextInt(1, 3);
		if(q->reward)
			q->reward->reward.removeInvalidCreatures(describeArmy());
		bool givesUnits = q->reward && !q->reward->reward.creatures.empty();
		q->mission.hasExtraCreatures = !(givesUnits || h3BugTakesArmy);
	}

	configuration.canRefuse = true;
	configuration.visitMode = Rewardable::EVisitMode::VISIT_ONCE;
	configuration.selectMode = Rewardable::ESelectMode::SELECT_PLAYER;
}

void SeerHut::initObj(IGameRandomizer & gameRandomizer)
{
	init(gameRandomizer.getDefault());

	CRewardableObject::initObj(gameRandomizer);

	setObjToKill();

	for(const auto & qp : allQuests())
	{
		Quest & q = *qp;
		q.defineQuestName();

		// A HOTA_SCRIPTED quest is intentionally limiter-less (its condition is Lua-evaluated), so an
		// empty limiter must not be read as "nothing to do" here like it is for every other mission kind.
		// init() has already set hasExtraCreatures, which is a payment rule rather than a requirement,
		// so the baseline to compare against must carry the same value.
		Rewardable::Limiter emptyMission;
		emptyMission.hasExtraCreatures = q.mission.hasExtraCreatures;

		if(q.mission == emptyMission && q.missionKind != EQuestMission::HOTA_SCRIPTED)
			q.isCompleted = true;

		if(q.missionKind == EQuestMission::NONE)
		{
			// same "hut stands abandoned" text as a hut without any offerable quest - it names the seer
			q.firstVisitText.appendTextID("core.seerhut.empty", q.completedOption);
			if(!seerNameTextID.empty())
				q.firstVisitText.replaceTextID(seerNameTextID);
		}
		else
			defineDefaultTexts(q);
	}

	selectInitialQuest();
	if(!isEmpty())
		getQuest().getCompletionText(cb, configuration.onSelect);
	syncActiveReward();
}

void QuestSource::defineDefaultTexts(Quest & q)
{
	if(q.missionKind == EQuestMission::KEYMASTER)
	{
		// border guard or gate: "you need the key" shown on first and on every blocked revisit
		if(q.firstVisitText.empty())
			q.firstVisitText.appendTextID("core.advevent", 18);
		if(q.nextVisitText.empty())
			q.nextVisitText.appendTextID("core.advevent", 18);
		return;
	}

	// texts of scripted quests are shown by their map script
	if(q.missionKind == EQuestMission::HOTA_SCRIPTED)
		return;

	const std::string & questName = Quest::missionName(q.missionKind);
	if(q.firstVisitText.empty())
		q.firstVisitText.appendTextID(TextIdentifier("core", "seerhut", "quest", questName, Quest::missionState(0), q.textOption).get());
	if(q.nextVisitText.empty())
		q.nextVisitText.appendTextID(TextIdentifier("core", "seerhut", "quest", questName, Quest::missionState(1), q.textOption).get());
	if(q.completedText.empty())
		q.completedText.appendTextID(TextIdentifier("core", "seerhut", "quest", questName, Quest::missionState(2), q.textOption).get());
}

std::string SeerHut::getQuestGiverName() const
{
	return seerNameTextID; // empty for quest guards, which have no seer of their own
}

void SeerHut::setSeerName(CMap & map, const std::string & newName)
{
	seerNameTextID = mapRegisterLocalizedString("map", map, TextIdentifier("map", "seerHut", instanceName, "name"), newName);
}

bool QuestSource::isKeyGuard() const
{
	return getObjectHandler().getTypeQuest() != nullptr;
}

MetaString QuestSource::getObjectName() const
{
	if(!isKeyGuard())
		return CRewardableObject::getObjectName();

	MetaString result;
	result.appendTextID("core.tentcolr", subID.getNum());
	result.appendRawString(" ");
	result.append(CRewardableObject::getObjectName());
	return result;
}

MetaString QuestSource::buildText(PlayerColor player, bool onHover) const
{
	if(isKeyGuard())
	{
		MetaString text = getObjectName();
		text.appendEOL();
		text.append(keymasterVisitedText(this, player));
		return text;
	}

	bool questActive = !isEmpty() && getQuest().activeForPlayers.count(player);

	MetaString text;
	std::string seer = getQuestGiverName();
	if(!seer.empty() && questActive) // only a real seer hut names a seer; quest guards leave it empty
	{
		text.appendTextID("core.genrltxt", 347);
		text.replaceTextID(seer);
	}
	else
		text.append(getObjectName());

	if(questActive && getQuest().mission != Rewardable::Limiter{})
	{
		getQuest().getHoverText(cb, text, onHover);
	}
	return text;
}

MetaString QuestSource::getHoverText(PlayerColor player) const { return buildText(player, true); }
MetaString QuestSource::getHoverText(const CGHeroInstance * hero) const { return buildText(hero->getOwner(), true); }
MetaString QuestSource::getPopupText(PlayerColor player) const { return buildText(player, false); }
MetaString QuestSource::getPopupText(const CGHeroInstance * hero) const { return buildText(hero->getOwner(), false); }

std::vector<Component> QuestSource::getPopupComponents(PlayerColor player) const
{
	return getPopupComponents(player, nullptr);
}

std::vector<Component> QuestSource::getPopupComponents(const CGHeroInstance * hero) const
{
	return getPopupComponents(hero->getOwner(), hero);
}

std::vector<Component> QuestSource::getPopupComponents(PlayerColor player, const CGHeroInstance * hero) const
{
	std::vector<Component> result;
	if (!isEmpty() && getQuest().activeForPlayers.count(player))
		getQuest().loadComponents(result, hero);
	return result;
}

void QuestSource::setPropertyDer(ObjProperty what, ObjPropertyID identifier)
{
	if(what == ObjProperty::SEERHUT_VISITED)
		getQuest().activeForPlayers.emplace(identifier.as<PlayerColor>());
	if(what == ObjProperty::SEERHUT_COMPLETE)
		getQuest().isCompleted = true;
}

void SeerHut::setPropertyDer(ObjProperty what, ObjPropertyID identifier)
{
	switch(what)
	{
		case ObjProperty::SEERHUT_COMPLETE:
		{
			if(identifier.getNum())
				getQuest().isCompleted = true; // one-shot consumed; repeatables stay
			getQuest().activeForPlayers.clear();
			advancePending = true; // advance on the next visit, once the grant is done
			break;
		}
		case ObjProperty::SEERHUT_ADVANCE:
		{
			advanceToNextQuest();
			advancePending = false;
			onceVisitableObjectCleared = false; // let the next quest's reward be offered
			syncActiveReward();
			break;
		}
		default:
			QuestSource::setPropertyDer(what, identifier);
			break;
	}
}

void SeerHut::newTurn(IGameEventCallback & gameEvents, IGameRandomizer & gameRandomizer) const
{
	CRewardableObject::newTurn(gameEvents, gameRandomizer);
	if(!isEmpty() && (advancePending || !isQuestAvailable(getQuest()))) //finished / expired - skip to the next
		gameEvents.setObjPropertyValue(id, ObjProperty::SEERHUT_ADVANCE, true);
}

void SeerHut::onVisitStarted(IGameEventCallback & gameEvents) const
{
	// advance past a finished / expired active quest so the next one is offered, and the script
	// of a finished scripted quest is not run again
	if(!isEmpty() && (advancePending || !isQuestAvailable(getQuest())))
		gameEvents.setObjPropertyValue(id, ObjProperty::SEERHUT_ADVANCE, true);
}

void SeerHut::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	onVisitStarted(gameEvents);

	// scripted quest is handled by its map script, which only runs when the visit starts
	if(!getVisitScriptHandler().empty())
		return;

	InfoWindow iw;
	iw.player = h->getOwner();
	if(!isEmpty())
	{
		bool firstVisit = !getQuest().activeForPlayers.count(h->getOwner());
		bool failRequirements = !checkQuest(h);
		// border guard whose keymaster was already visited only asks whether to pass
		bool addToQuestLog = failRequirements || getQuest().missionKind != EQuestMission::KEYMASTER;

		if(firstVisit)
		{
			gameEvents.setObjPropertyID(id, ObjProperty::SEERHUT_VISITED, h->getOwner());
			if(addToQuestLog && !hasQuestInLog(h->getOwner()))
				gameEvents.addQuest(h->tempOwner, getQuestIdentity());
		}

		// keymaster first-visit text is the "no key" message, a guard visited with the key only asks to pass
		if(failRequirements || (firstVisit && getQuest().missionKind != EQuestMission::KEYMASTER))
		{
			getVisitText (iw.text, iw.components, firstVisit, h);

			gameEvents.showInfoDialog(&iw);
		}
		if(!failRequirements) // propose completion, also on first visit
		{
			CRewardableObject::onHeroVisit(gameEvents, h);
			return;
		}
	}
	else if(std::string timeoutText = getTimeoutTextID(); !timeoutText.empty())
	{
		iw.text.appendTextID(timeoutText);
		gameEvents.showInfoDialog(&iw);
	}
	else
	{
		// no active quest: pick a valid "empty seer" flavour without one
		ui8 emptyOption = allQuests().empty() ? 0 : allQuests().front()->completedOption;
		iw.text.appendTextID("core.seerhut.empty", emptyOption);
		if(!seerNameTextID.empty())
			iw.text.replaceTextID(seerNameTextID);
		gameEvents.showInfoDialog(&iw);
	}
}

bool SeerHut::allowsFullArmyRemoval() const
{
	bool seerGivesUnits = getQuest().reward && !getQuest().reward->reward.creatures.empty();
	bool h3BugSettingEnabled = cb->getSettings().getBoolean(EGameSettings::MAP_OBJECTS_H3_BUG_QUEST_TAKES_ENTIRE_ARMY);
	return seerGivesUnits || h3BugSettingEnabled;
}

void SeerHut::blockingDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, int32_t answer, const JsonNode & visitState) const
{
	if(answer)
	{
		getQuest().takeRequirements(gameEvents, hero, allowsFullArmyRemoval());
		gameEvents.setObjPropertyValue(id, ObjProperty::SEERHUT_COMPLETE, !getQuest().repeatedQuest); //mission complete
	}
	if(!answerBlockingDialog(gameEvents, hero, answer, visitState))
		offerNextQuest(gameEvents, hero);
}

void SeerHut::experienceApplied(IGameEventCallback & gameEvents, const CGHeroInstance * hero, const JsonNode & visitState) const
{
	if(!resumeAfterExperience(gameEvents, hero, visitState))
		offerNextQuest(gameEvents, hero);
}

void SeerHut::garrisonDialogClosed(IGameEventCallback & gameEvents, const CGHeroInstance * hero, const JsonNode & visitState) const
{
	if(!closeGarrisonDialog(gameEvents, hero, visitState))
		offerNextQuest(gameEvents, hero);
}

// The three callers above are every point at which granting a reward can come to an end:
// inline, after a hero / commander level-up, or after a garrison dialog for creatures the
// hero had no room for. Each calls this only once nothing of the grant is left open.
void SeerHut::offerNextQuest(IGameEventCallback & gameEvents, const CGHeroInstance * hero) const
{
	if(!advancePending)
		return; // no quest was finished, or the next one is already being offered

	// a hut whose only offer is a repeatable quest must not re-offer it on the spot,
	// or the hero could hand it in over and over without ever leaving the tile
	if(!hasAnotherOfferableQuest())
		return;

	// the reward that was just granted tears the hut down - there is nothing left to visit
	if(getQuest().reward && getQuest().reward->reward.removeObject)
		return;

	gameEvents.setObjPropertyValue(id, ObjProperty::SEERHUT_ADVANCE, true);
	onHeroVisit(gameEvents, hero); // still the same visit: the seer simply states his next quest
}

void SeerHut::serializeJsonOptions(JsonSerializeFormat & handler)
{
	CRewardableObject::serializeJsonOptions(handler);
	handler.serializeString("seerName", seerNameTextID);

	int version = 2; // versions of serialization, 0 is the oldest one
	if(!handler.saving)
	{
		if (handler.getCurrent()["quest"].isStruct())
			version = 1;
		if (handler.getCurrent()["reward"].isStruct())
			version = 0;
	}

	switch(version)
	{
		case 0:
			readReward17(handler);
			readLegacyReward(handler);
			break;
		case 1:
			readReward17(handler);
			break;
		default:
			readOrWriteReward18(handler);
	}

	// rewards of older formats now live in quests, and a stale copy would bring back a reward removed in the editor
	if(!handler.saving)
		configuration.info.clear();
}

void SeerHut::readOrWriteReward18(JsonSerializeFormat & handler)
{
	JsonArraySerializer questsArray = handler.enterArray("quests");
	if(handler.saving)
	{
		int size = allQuests().size();
		questsArray.resize(size, JsonNode::JsonType::DATA_VECTOR);
		for (int i = 0; i<size; i++)
		{
			auto questSerializer = questsArray.enterStruct(i);
			allQuests()[i]->serializeJson(handler);
		}
	} else
	{
		int size = questsArray.size();
		for (int i = 0; i<size; i++)
		{
			auto & quest = addQuest();
			auto questSerializer = questsArray.enterStruct(i);
			quest.serializeJson(handler);
			// maps saved before quests stored own rewards keep them in rewardable, in quest order
			if(!quest.reward && i < static_cast<int>(configuration.info.size()))
				quest.reward = configuration.info[i];
		}
	}
}

void SeerHut::readReward17(JsonSerializeFormat & handler)
{
	auto s = handler.enterStruct("quest");
	addQuest().serializeJson(handler);
	if (!configuration.info.empty())
		allQuestsEditor()[0]->reward = configuration.info[0];
}

void SeerHut::readLegacyReward(JsonSerializeFormat & handler)
{
	//backward compatibility for VCMI maps that use old SeerHut format
	auto s = handler.enterStruct("reward");
	const JsonNode & rewardsJson = handler.getCurrent();

	if (rewardsJson.Struct().empty())
		return;
	
	std::string fullIdentifier;
	std::string metaTypeName;
	std::string scope;
	std::string identifier;

	auto iter = rewardsJson.Struct().begin();
	fullIdentifier = iter->first;

	ModUtility::parseIdentifier(fullIdentifier, scope, metaTypeName, identifier);
	if(!std::set<std::string>{"resource", "primarySkill", "secondarySkill", "artifact", "spell", "creature", "experience", "mana", "morale", "luck"}.count(metaTypeName))
		return;

	int val = 0;
	handler.serializeInt(fullIdentifier, val);
	
	auto rawId = [&]{ return *LIBRARY->identifiers()->getIdentifier(ModScope::scopeMap(), fullIdentifier, false); };

	Rewardable::VisitInfo vinfo;
	auto & reward = vinfo.reward;
	if(metaTypeName == "experience")
		reward.heroExperience = val;
	if(metaTypeName == "mana")
		reward.manaDiff = val;
	if(metaTypeName == "morale")
		reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::MORALE, BonusSource::OBJECT_INSTANCE, val, BonusSourceID(id)));
	if(metaTypeName == "luck")
		reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::LUCK, BonusSource::OBJECT_INSTANCE, val, BonusSourceID(id)));
	if(metaTypeName == "resource")
		reward.resources[rawId()] = val;
	if(metaTypeName == "primarySkill")
		reward.primary.at(rawId()) = val;
	if(metaTypeName == "secondarySkill")
		reward.secondary[rawId()] = val;
	if(metaTypeName == "artifact")
		reward.grantedArtifacts.push_back(rawId());
	if(metaTypeName == "spell")
		reward.spells.push_back(rawId());
	if(metaTypeName == "creature")
		reward.creatures.emplace_back(rawId(), val);
	
	vinfo.visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
	configuration.info.push_back(vinfo);

	if (!configuration.info.empty())
		allQuestsEditor()[0]->reward = configuration.info[0];
}

void QuestGuard::init(vstd::RNG & rand)
{
	blockVisit = true;
}

bool QuestGuard::passableFor(PlayerColor color) const
{
	return getQuest().isCompleted;
}

void QuestSource::serializeJsonSingleQuest(JsonSerializeFormat & handler)
{
	//quest only, do not call base class
	if(!handler.saving && allQuests().empty())
		addQuest(); // guards and gates carry a single quest; create it to read into
	auto s = handler.enterStruct("quest");
	getQuest().serializeJson(handler);
}

void QuestGuard::serializeJsonOptions(JsonSerializeFormat & handler)
{
	serializeJsonSingleQuest(handler);
}

MetaString QuestSource::keymasterVisitedText(const CGObjectInstance * keyObject, PlayerColor player)
{
	return visitedTxt(keyObject->cb->getPlayerState(player)->wasKeymasterVisited(keyObject->subID));
}

MetaString KeymasterTent::getHoverText(PlayerColor player) const
{
	MetaString result = getObjectName();
	result.appendEOL();
	result.append(visitedTxt(cb->getPlayerState(player)->wasKeymasterVisited(subID)));
	return result;
}

MetaString KeymasterTent::getObjectName() const
{
	MetaString result;
	result.appendTextID("core.tentcolr", subID.getNum());
	result.appendRawString(" ");
	result.append(CGObjectInstance::getObjectName());
	return result;
}

bool KeymasterTent::wasVisited (PlayerColor player) const
{
	return cb->getPlayerState(player)->wasKeymasterVisited(subID);
}

void KeymasterTent::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	int txt_id;
	if (!wasVisited (h->getOwner()) )
	{
		ChangeObjectVisitors cow;
		cow.mode = ChangeObjectVisitors::VISITOR_ADD_PLAYER;
		cow.hero = h->id;
		cow.object = id;
		gameEvents.sendAndApply(cow);
		txt_id=19;
	}
	else
		txt_id=20;
	h->showInfoDialog(gameEvents, txt_id);
}

void QuestGate::initObj(IGameRandomizer & gameRandomizer)
{
	CRewardableObject::initObj(gameRandomizer);

	if(allQuests().empty())
		return; // a gate without any quest is a doorway that stands open

	Quest & quest = getQuest();
	quest.defineQuestName();
	quest.textOption = gameRandomizer.getDefault().nextInt(3, 5); // "the guards ..." variants of the quest texts
	defineDefaultTexts(quest);
}

void QuestGate::serializeJsonOptions(JsonSerializeFormat & handler)
{
	serializeJsonSingleQuest(handler);
}

bool QuestGate::requiresVisitBeforePassing(PlayerColor player) const
{
	const auto * quest = getActiveQuest();
	// the player learns of a border gate from the keymaster tent, so it needs no first visit
	return quest && !quest->isKnownTo(player) && quest->missionKind != EQuestMission::KEYMASTER;
}

bool QuestGate::isScripted() const
{
	return !allQuests().empty() && getQuest().missionKind == EQuestMission::HOTA_SCRIPTED;
}

void QuestGate::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	// open scripted gate has no visit effect
	if(allQuests().empty() || isScripted())
		return;

	// deadline passed or quest not offered on this difficulty - it can never be met, so the gate stays shut
	if(!isQuestAvailable(getQuest()))
	{
		if(std::string timeoutText = getTimeoutTextID(); !timeoutText.empty())
		{
			InfoWindow iw;
			iw.player = h->getOwner();
			iw.text.appendTextID(timeoutText);
			gameEvents.showInfoDialog(&iw);
		}
		else
			h->showInfoDialog(gameEvents, 18);
		return;
	}

	// the player has seen the gate and now knows what it asks for - the pathfinder
	// only routes heroes through a gate whose quest is known
	bool firstVisit = !getQuest().isKnownTo(h->getOwner());
	if(firstVisit)
		gameEvents.setObjPropertyID(id, ObjProperty::SEERHUT_VISITED, h->getOwner());

	if(checkQuest(h))
	{
		// satisfied: a toll gate charges the limiter cost on every passage and
		// is never persistently "completed"; a non-toll gate just lets the hero pass.
		if(getQuest().isToll())
			getQuest().takeRequirements(gameEvents, h, false);
		return;
	}

	InfoWindow iw;
	iw.player = h->getOwner();
	getVisitText(iw.text, iw.components, firstVisit, h);
	gameEvents.showInfoDialog(&iw);

	// same-colour borders are one type-quest, logged once for the player
	if(!hasQuestInLog(h->getOwner()))
		gameEvents.addQuest(h->tempOwner, getQuestIdentity());
}

bool QuestGate::passableFor(PlayerColor color) const
{
	if(allQuests().empty())
		return true;

	// limiter of a scripted quest is empty, the gate is opened only by its script
	if(isScripted())
		return getQuest().isCompleted;

	if(!isQuestAvailable(getQuest()))
		return false;

	// player-level fallback (no hero context): only the keymaster-key limiter can
	// be evaluated here; hero-dependent limiters are resolved in passableFor(hero).
	for(const auto & key : getQuest().mission.requiredKeys)
		if(!cb->getPlayerState(color)->wasKeymasterVisited(key))
			return false;
	return true;
}

bool QuestGate::passableFor(const CGHeroInstance * hero) const
{
	// Passable once the limiter is satisfied. For a toll gate this means the hero
	// currently holds the goods (i.e. can pay); checkQuest re-checks every pass.
	if(allQuests().empty())
		return true;

	if(isScripted())
		return getQuest().isCompleted;

	return isQuestAvailable(getQuest()) && checkQuest(hero);
}
