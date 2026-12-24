/*
 * Quest.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "CRewardableObject.h"
#include "../ResourceSet.h"
#include "../serializer/Serializeable.h"
#include "../texts/MetaString.h"
#include "../networkPacks/Component.h"

class CGCreature;
class CMap;
struct QuestInfo;

enum class EQuestMission {
	NONE = 0,
	LEVEL = 1,
	PRIMARY_SKILL = 2,
	KILL_HERO = 3,
	KILL_CREATURE = 4,
	ARTIFACT = 5,
	ARMY = 6,
	RESOURCES = 7,
	HERO = 8,
	PLAYER = 9,
	/// Parse-time only: appears solely in CMapLoaderH3M::readQuest, which rewrites it
	/// to HOTA_HERO_CLASS / HOTA_REACH_DATE / HOTA_GAME_DIFFICULTY / HOTA_SCRIPTED
	/// before returning. No in-memory Quest ever holds this value.
	HOTA_MULTI_PLACEHOLDER = 10,
	// end of H3 missions

	KEYMASTER = 11,
	HOTA_HERO_CLASS = 12,
	HOTA_REACH_DATE = 13,
	HOTA_GAME_DIFFICULTY = 14,
	HOTA_SCRIPTED = 15,
};

class DLL_LINKAGE Quest final : public Serializeable
{
public:

	static const std::string & missionName(EQuestMission index);
	static const std::string & missionState(int index);
	
	EQuestMission missionKind = EQuestMission::NONE;

	si32 lastDay = -1; //after this day (first day is 0) mission cannot be completed; if -1 - no limit
	Rewardable::Limiter mission;
	bool repeatedQuest = false;
	bool isCompleted = false;
	std::set<PlayerColor> activeForPlayers;

	/// HotA scripted quest: id of the questEvents handler this quest's condition/reward logic lives in
	std::string scriptHandler;

	/// HotA scripted quest: hint text last set by the script, shown in the quest log and on hover
	MetaString scriptHintText;
	/// HotA scripted quest: icons last set by the script, shown with the hint in the quest log
	std::vector<Component> scriptHintComponents;

	// following fields are used only for kill creature/hero missions, the original
	// objects became inaccessible after their removal, so we need to store info
	// needed for messages / hover text. Hero name and portrait also keep the map
	// customization of the hero that a "be a specific hero" mission asks for
	ui8 textOption = 0;
	ui8 completedOption = 0;
	CreatureID stackToKill;
	ui8 stackDirection = 0;
	std::string heroNameTextID; //backup of hero name identifier, the hero itself is gone by then
	HeroTypeID heroPortrait;

	/// Map-defined message for the quest running out of time
	std::string timeoutTextID;

	MetaString firstVisitText;
	MetaString nextVisitText;
	MetaString completedText;

	/// Reward granted on completing this quest; the active quest's reward is
	/// mirrored into the owning object's configuration.info at runtime.
	std::optional<Rewardable::VisitInfo> reward;

	static bool checkMissionArmy(const Quest * q, const CCreatureSet * army);
	bool checkQuest(const CGHeroInstance * h) const; //determines whether the quest is complete or not

	/// True once the player has been shown this quest (i.e. is aware of its requirements).
	bool isKnownTo(PlayerColor player) const { return activeForPlayers.count(player) != 0; }
	void getVisitText(const IGameInfoCallback * cb, MetaString &text, std::vector<Component> & components, bool FirstVisit, const CGHeroInstance * h = nullptr) const;
	/// Components of the mission, with the map-customized portrait of the required hero
	void loadComponents(std::vector<Component> & components, const CGHeroInstance * h) const;
	void getCompletionText(const IGameInfoCallback * cb, MetaString &text) const;
	void getHoverText(const IGameInfoCallback * cb, MetaString &text, bool onHover) const;
	void getQuestlogText(const IGameInfoCallback * cb, MetaString &text, bool onHover) const;
	/// Removes the consumable goods the limiter demands (artifacts / creatures /
	/// resources) from the hero — the "cost" of the quest. Does NOT mark the quest
	/// completed; callers handle completion/removal separately.
	void takeRequirements(IGameEventCallback & gameEvents, const CGHeroInstance * h, bool allowFullArmyRemoval) const;
	void addTextReplacements(const IGameInfoCallback * cb, MetaString &out, std::vector<Component> & components) const;
	void addKillTargetReplacements(MetaString &out) const;
	void defineQuestName();

	/// A quest is a "toll" when satisfying it surrenders consumable goods
	/// (resources / artifacts / creatures) — exactly what takeRequirements removes.
	/// Checked against the limiter because map quests store the cost there; if a
	/// separate "taken reward" is ever modelled, the check should move to it.
	bool isToll() const;

	template <typename Handler> void serialize(Handler &h)
	{
		if(!h.hasFeature(Handler::Version::QUEST_REWORK))
		{
			si32 legacyQuestInstanceID = 0; // removed Quest::qid
			h & legacyQuestInstanceID;
		}
		h & isCompleted;
		if(h.hasFeature(Handler::Version::REPEATABLE_QUESTS))
			h & repeatedQuest; // older saves lost it, so their repeatable quests turn one-time
		h & activeForPlayers;
		h & lastDay;
		h & textOption;
		h & stackToKill;
		h & stackDirection;
		h & heroNameTextID;
		h & heroPortrait;
		h & firstVisitText;
		h & nextVisitText;
		h & completedText;
		if(h.hasFeature(Handler::Version::SCRIPT_VARIABLES))
		{
			h & scriptHandler;
			h & scriptHintText;
		}
		if(h.hasFeature(Handler::Version::QUEST_HINT_COMPONENTS))
			h & scriptHintComponents;
		if(h.hasFeature(Handler::Version::SEER_HUT_NAME_TEXT_ID))
			h & timeoutTextID; // older saves hold a quest giver name here instead
		// legacy "text was customized" flags; now derived on the fly from text
		// emptiness in initObj. Kept on the wire for save compatibility.
		bool isCustomFirst = !firstVisitText.empty();
		bool isCustomNext = !nextVisitText.empty();
		bool isCustomComplete = !completedText.empty();
		h & isCustomFirst;
		h & isCustomNext;
		h & isCustomComplete;
		h & completedOption;
		// legacy serialized field; in memory the kind is the derived missionKind enum,
		// recomputed from the limiter below. Kept on the wire for save compatibility.
		std::string questName;
		if(h.saving)
			questName = missionName(missionKind);
		h & questName;
		h & mission;
		if(!h.hasFeature(Handler::Version::QUEST_REWORK))
		{
			// legacy single kill target; QUEST_REWORK stores the full
			// mission.destroyedObjects vector in the limiter instead
			ObjectInstanceID killTarget;
			h & killTarget;
			if(killTarget.hasValue())
				mission.destroyedObjects.push_back(killTarget);
		}
		if(h.hasFeature(Handler::Version::QUEST_REWORK))
			h & reward;
		if(!h.saving)
			defineQuestName();
	}

	void serializeJson(JsonSerializeFormat & handler);
};

/// Narrow, read-only view of a quest-carrying object for outside consumers (AI,
/// pathfinder, quest log). Reached via CGObjectInstance::asQuestSource() so callers
class DLL_LINKAGE IQuestSource
{
public:
	virtual ~IQuestSource() = default;

	/// Active quest (mission/limiter, checkQuest, isToll); nullptr when none is offered.
	virtual const Quest * getActiveQuest() const = 0;

	/// True for objects that gate a hero's passage behind a quest - quest guards (a hard
	/// obstacle, always blocked-visitable) and quest gates (a doorway that opens once the
	/// quest is satisfied). False for seer huts, which are optional visits.
	virtual bool requiresQuestToPass() const = 0;

	/// True when a hero of this player must stop on this object before passing through it.
	virtual bool requiresVisitBeforePassing(PlayerColor player) const { return false; }

	/// Quest-log identity: a shared type-quest (keymaster colour) for border guards/gates,
	/// otherwise this object's own instance id.
	virtual QuestInfo getQuestIdentity() const = 0;

	/// Text identifier of the quest giver's display name, empty if the object has none (only seer huts do).
	virtual std::string getQuestGiverName() const { return {}; }
};

/// Abstract base for rewardable objects that gate a reward behind a Quest.
class DLL_LINKAGE QuestSource : public CRewardableObject, public IQuestSource
{
	// Seer Huts may carry several quests; only one is active at a time and it is
	// the same for every player. A source with no offerable quest has no active
	// quest, and this vector may legitimately be empty.
	std::vector<std::shared_ptr<Quest>> quests;
	si32 currentQuestIndex = 0;
public:
	using CRewardableObject::CRewardableObject;

	/// The active quest. Only valid when !isEmpty(); throws otherwise (a source
	/// with no offerable quest has no active quest — check isEmpty() first).
	const Quest & getQuest() const { return *quests.at(currentQuestIndex); }
	Quest & getQuest() { return *quests.at(currentQuestIndex); }

	/// All quests this source owns (loader / setup use).
	const std::vector<std::shared_ptr<Quest>> & allQuests() const { return quests; }
	std::vector<std::shared_ptr<Quest>> & allQuestsEditor() { return quests; }
	/// Appends a fresh quest and returns it (loader use).
	Quest & addQuest();

	bool checkQuest(const CGHeroInstance * h) const;

	// "Visited / not visited" popup text for a keymaster tent or border guard/gate;
	// kept here for the cross-DLL client KeymasterPopup caller.
	static MetaString keymasterVisitedText(const CGObjectInstance * keyObject, PlayerColor player);

	std::string getVisitScriptHandler() const override;

	const IQuestSource * asQuestSource() const override { return this; }
	const Quest * getActiveQuest() const override { return isEmpty() ? nullptr : &getQuest(); }
	bool requiresQuestToPass() const override { return false; }
	QuestInfo getQuestIdentity() const override;
	/// Stays visible to any player holding this source in their active quest log,
	/// so a quest-log entry under fog of war can still resolve its source object.
	bool isVisibleFor(PlayerColor player) const override;

	void getVisitText(MetaString & text, std::vector<Component> & components, bool FirstVisit, const CGHeroInstance * h = nullptr) const;

	MetaString getObjectName() const override;
	MetaString getHoverText(PlayerColor player) const override;
	MetaString getHoverText(const CGHeroInstance * hero) const override;
	MetaString getPopupText(PlayerColor player) const override;
	MetaString getPopupText(const CGHeroInstance * hero) const override;
	std::vector<Component> getPopupComponents(PlayerColor player) const override;
	std::vector<Component> getPopupComponents(const CGHeroInstance * hero) const override;
	std::vector<Component> getPopupComponents(PlayerColor player, const CGHeroInstance * hero) const;

	/// Remembers the name and portrait of the hero a "be a specific hero" mission asks for, as placed on the map
	void resolveRequiredHero(const CMap & map);
	/// Sets up the quest of a border guard or gate loaded from a pre-QUEST_REWORK save
	void restoreLegacyKeyGuardQuest();

	template <typename Handler> void serialize(Handler & h)
	{
		h & static_cast<CRewardableObject&>(*this);
		if(h.hasFeature(Handler::Version::QUEST_REWORK))
		{
			h & quests;
			h & currentQuestIndex;
			h & advancePending;
		}
		else
		{
			// legacy single-quest layout: wrap into a one-element vector
			quests.resize(1);
			h & quests[0];
			currentQuestIndex = 0;
			// legacy saves kept the reward only in the object configuration
			if(quests[0] && !configuration.info.empty())
				quests[0]->reward = configuration.info.back();
		}
	}
protected:
	// the active quest finished; advance to the next one on the following visit / turn
	// (deferred so configuration.info is never rebuilt while a reward grant is pending)
	bool advancePending = false;

	/// True when no quest can currently be offered (all one-shots done / expired);
	/// such a source has no active quest, so getQuest() must not be called.
	bool isEmpty() const;
	/// Offerable now: not expired by deadline or difficulty, not a consumed one-shot.
	bool isQuestAvailable(const Quest & q) const;
	/// True once the deadline of the quest has passed.
	bool isQuestExpired(const Quest & q) const;
	/// Map-defined message of the active quest if its deadline has passed without completion, empty otherwise.
	std::string getTimeoutTextID() const;
	/// Move the active quest to the next offerable one (loops within repeatables).
	void advanceToNextQuest();
	/// True when some quest other than the active one can be offered - advancing would
	/// actually move on, rather than land back on a lone repeatable quest.
	bool hasAnotherOfferableQuest() const;
	/// Pick the first offerable quest as active.
	void selectInitialQuest();
	/// Mirror the active quest's reward into configuration.info.
	void syncActiveReward();
	/// Records that a player has been shown the active quest (SEERHUT_VISITED).
	void setPropertyDer(ObjProperty what, ObjPropertyID identifier) override;
	/// Object name / seer header followed by the active quest's rollover; onHover
	/// picks the short hover variant, otherwise the longer description variant.
	MetaString buildText(PlayerColor player, bool onHover) const;
	/// Border guard or gate of a keymaster colour, whose quest comes from its object type
	bool isKeyGuard() const;
	/// Fills the visit and completion texts the map left empty with the defaults of the quest's mission kind.
	static void defineDefaultTexts(Quest & quest);
	/// H3M-shaped JSON layout: a single "quest" struct and no separate reward. Used by
	/// quest guards and quest gates; seer huts store a "quests" array instead.
	void serializeJsonSingleQuest(JsonSerializeFormat & handler);
	/// True once `player` already holds this source's quest-log entry (border guards/gates
	/// of a colour share one entry, so the first visited instance is enough).
	bool hasQuestInLog(PlayerColor player) const;
};

class DLL_LINKAGE SeerHut : public QuestSource
{
public:
	using QuestSource::QuestSource;

	/// Randomly rolled on map start; the active quest may override it with a name of its own.
	std::string seerNameTextID;

	/// Only set when loading a pre-SEER_HUT_NAME_TEXT_ID save, consumed by CGameState::updateOnLoad
	std::string legacySeerName;

	std::string getQuestGiverName() const override;

	/// Registers a name kept as free-form text in the map text container and points this hut at it
	void setSeerName(CMap & map, const std::string & newName);

	void initObj(IGameRandomizer & gameRandomizer) override;
	void newTurn(IGameEventCallback & gameEvents, IGameRandomizer & gameRandomizer) const override;
	void onVisitStarted(IGameEventCallback & gameEvents) const override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	void blockingDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, int32_t answer, const JsonNode & visitState) const override;
	void experienceApplied(IGameEventCallback & gameEvents, const CGHeroInstance * hero, const JsonNode & visitState) const override;
	void garrisonDialogClosed(IGameEventCallback & gameEvents, const CGHeroInstance * hero, const JsonNode & visitState) const override;

	virtual void init(vstd::RNG & rand);
	void setObjToKill(); //remember creatures / heroes to kill after they are initialized
	/// A quest guard reward may empty the visiting hero's army when the H3 bug setting is on.
	bool allowsFullArmyRemoval() const;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<QuestSource&>(*this);
		if(h.hasFeature(Handler::Version::SEER_HUT_NAME_TEXT_ID))
			h & seerNameTextID;
		else
			h & legacySeerName;
	}
protected:
	/// Once the reward of a finished quest is fully handed over, move on to the next
	/// quest and state it right away - still as part of the visit that finished it.
	void offerNextQuest(IGameEventCallback & gameEvents, const CGHeroInstance * hero) const;
	void setPropertyDer(ObjProperty what, ObjPropertyID identifier) override;

	void serializeJsonOptions(JsonSerializeFormat & handler) override;
	/// Loads reward from old VCMI maps that used single "reward" entry
	void readOrWriteReward18(JsonSerializeFormat & handler);
	void readReward17(JsonSerializeFormat & handler);
	void readLegacyReward(JsonSerializeFormat & handler);
};

class DLL_LINKAGE QuestGuard : public SeerHut
{
public:
	using SeerHut::SeerHut;

	void init(vstd::RNG & rand) override;

	bool requiresQuestToPass() const override { return true; }
	bool passableFor(PlayerColor color) const override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<SeerHut&>(*this);
	}
protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;
};

/// Reads the pre-QUEST_REWORK CGBorderGuard/CGBorderGate byte layout
/// (a Quest pointer followed by the CGObjectInstance base) into a quest source
/// and rebuilds its quest from the object type.
template<typename Handler>
void loadLegacyBorderGuard(Handler & h, QuestSource & object)
{
	std::shared_ptr<Quest> legacyQuest; // always empty, 1.7 border guards kept all their logic in code
	h & legacyQuest;
	h & static_cast<CGObjectInstance&>(object);
	object.restoreLegacyKeyGuardQuest();
}

/// Key/toll gate: stays in place, passable for a player once its limiter is met
/// (border gates require the matching keymaster key). A gate without any quest always stands open,
/// one whose quest expired or is not offered on this difficulty never opens.
class DLL_LINKAGE QuestGate : public QuestSource
{
public:
	using QuestSource::QuestSource;

	void initObj(IGameRandomizer & gameRandomizer) override;
	bool requiresQuestToPass() const override { return true; }
	bool requiresVisitBeforePassing(PlayerColor player) const override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;
	bool passableFor(PlayerColor color) const override;
	bool passableFor(const CGHeroInstance * hero) const override;

protected:
	void serializeJsonOptions(JsonSerializeFormat & handler) override;

private:
	/// Gate of HotA scripted quest, which only its script can open
	bool isScripted() const;

public:

	template <typename Handler> void serialize(Handler & h)
	{
		// type id 12 served the legacy CGBorderGate; pre-QUEST_REWORK saves carry its layout
		if(h.hasFeature(Handler::Version::QUEST_REWORK))
			h & static_cast<QuestSource&>(*this);
		else
			loadLegacyBorderGuard(h, *this);
	}
};

class KeymasterTent : public CGObjectInstance
{
public:
	using CGObjectInstance::CGObjectInstance;

	bool wasVisited(PlayerColor player) const override;

	MetaString getObjectName() const override;
	MetaString getHoverText(PlayerColor player) const override;
	void onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const override;

	template <typename Handler> void serialize(Handler &h)
	{
		h & static_cast<CGObjectInstance&>(*this);
	}
};
