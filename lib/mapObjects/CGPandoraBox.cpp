/*
 * CGPandoraBox.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "CGPandoraBox.h"

#include <vcmi/spells/Spell.h>
#include <vcmi/spells/Service.h>

#include "../CSoundBase.h"

#include "../CSkillHandler.h"
#include "../StartInfo.h"
#include "../callback/IGameInfoCallback.h"
#include "../callback/IGameEventCallback.h"
#include "../json/JsonNode.h"
#include "../constants/StringConstants.h"
#include "../networkPacks/PacksForClient.h"
#include "../networkPacks/PacksForClientBattle.h"
#include "CGHeroInstance.h"
#include "../serializer/JsonSerializeFormat.h"

void CGPandoraBox::init()
{
	blockVisit = true;
	configuration.info.emplace_back();
	configuration.info.back().visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
	
	for(auto & i : configuration.info)
	{
		i.reward.removeObject = true;
		if(!message.empty() && i.message.empty() && stacksCount() == 0)
			i.message = message;
	}
}

void CGPandoraBox::initObj(IGameRandomizer & gameRandomizer)
{
	for(auto & visitInfo : configuration.info)
		visitInfo.reward.removeInvalidCreatures(describeArmy());

	init();
	
	CRewardableObject::initObj(gameRandomizer);
}

void CGPandoraBox::showRewardMessage(IGameEventCallback & gameEvents, const CGHeroInstance * h, int index) const
{
	auto vi = configuration.info.at(index);
	if(!vi.message.empty())
	{
		CRewardableObject::showRewardMessage(gameEvents, h, index);
		return;
	}
	
	//split reward message for pandora box
	auto setText = [](bool cond, int posId, int negId, const CGHeroInstance * h)
	{
		MetaString text;
		text.appendLocalString(EMetaText::ADVOB_TXT, cond ? posId : negId);
		text.replaceTextID(h->getNameTextID());
		return text;
	};
	
	auto sendInfoWindow = [&](const MetaString & text, const Rewardable::Reward & reward)
	{
		InfoWindow iw;
		iw.player = h->tempOwner;
		iw.text = text;
		reward.loadComponents(iw.components, h);
		iw.type = EInfoWindowMode::MODAL;
		if(!iw.components.empty())
		{
			gameEvents.showInfoDialog(&iw);
			return true;
		}
		return false;
	};

	Rewardable::Reward temp;
	temp.heroExperience = vi.reward.heroExperience;
	temp.heroLevel = vi.reward.heroLevel;
	temp.primary = vi.reward.primary;
	temp.secondary = vi.reward.secondary;
	temp.heroBonuses = vi.reward.heroBonuses;
	temp.manaDiff = vi.reward.manaDiff;
	temp.manaPercentage = vi.reward.manaPercentage;
	
	MetaString txt;
	if(!vi.reward.spells.empty())
		txt = setText(temp.spells.size() == 1, 184, 188, h);
	
	if(vi.reward.heroExperience || vi.reward.heroLevel || !vi.reward.secondary.empty())
		txt = setText(true, 175, 175, h);
	
	for(int i : vi.reward.primary)
	{
		if(i)
		{
			txt = setText(true, 175, 175, h);
			break;
		}
	}
	
	if(vi.reward.manaDiff || vi.reward.manaPercentage >= 0)
		txt = setText(temp.manaDiff > 0, 177, 176, h);
	
	for(auto b : vi.reward.heroBonuses)
	{
		if(b->val && b->type == BonusType::MORALE)
			txt = setText(b->val > 0, 179, 178, h);
		if(b->val && b->type == BonusType::LUCK)
			txt = setText(b->val > 0, 181, 180, h);
	}
	sendInfoWindow(txt, temp);
	
	//resource message
	temp = Rewardable::Reward{};
	temp.resources = vi.reward.resources;
	sendInfoWindow(setText(vi.reward.resources.marketValue() > 0, 183, 182, h), temp);
	
	//artifacts message
	temp = Rewardable::Reward{};
	temp.grantedArtifacts = vi.reward.grantedArtifacts;
	sendInfoWindow(setText(true, 183, 183, h), temp);
	
	//creatures message
	temp = Rewardable::Reward{};
	temp.creatures = vi.reward.creatures;
	txt.clear();
	if(!vi.reward.creatures.empty())
	{
		MetaString loot;
		for(auto c : vi.reward.creatures)
		{
			loot.appendRawString("%s");
			loot.replaceName(c);
		}
		
		if(vi.reward.creatures.size() == 1 && vi.reward.creatures[0].getCount() == 1)
			txt.appendTextID("core.advevent.185");
		else
			txt.appendTextID("core.advevent.186");
		
		txt.replaceRawString(loot.buildList(LIBRARY->staticTexts()));
		txt.replaceTextID(h->getNameTextID());
	}
	sendInfoWindow(txt, temp);
	
	//everything else
	temp = vi.reward;
	temp.heroExperience = 0;
	temp.heroLevel = 0;
	temp.secondary.clear();
	temp.primary.clear();
	temp.resources = ResourceSet();
	temp.manaDiff = 0;
	temp.manaPercentage = -1;
	temp.spells.clear();
	temp.creatures.clear();
	temp.heroBonuses.clear();
	temp.grantedArtifacts.clear();
	sendInfoWindow(setText(true, 175, 175, h), temp);
}

void CGPandoraBox::showSpellRewardMessage(IGameEventCallback & gameEvents, const Rewardable::VisitInfo & visitInfo, const CGHeroInstance * h) const
{
	// an object with its own message shows it instead of the split reward messages, see showRewardMessage
	if(!visitInfo.message.empty())
		return;

	Rewardable::Reward learnedSpells;
	Rewardable::Reward wisdomBlockedSpells;
	Rewardable::Reward spellbookBlockedSpells;
	for(const auto & spell : visitInfo.reward.spells)
	{
		const auto * spellEntity = spell.toEntity(LIBRARY);
		if(h->canLearnSpell(spellEntity, true))
			learnedSpells.spells.push_back(spell);
		else if(!h->hasSpellbook() && !h->spellbookContainsSpell(spell))
			spellbookBlockedSpells.spells.push_back(spell);
		else if(h->hasSpellbook() && !h->spellbookContainsSpell(spell) && spellEntity->getLevel() > h->maxSpellLevel())
			wisdomBlockedSpells.spells.push_back(spell);
	}

	const auto sendInfoWindow = [&](const MetaString & text, const Rewardable::Reward & reward)
	{
		if(reward.spells.empty())
			return;

		InfoWindow iw;
		iw.player = h->tempOwner;
		iw.text = text;
		reward.loadComponents(iw.components, h);
		iw.type = EInfoWindowMode::MODAL;
		gameEvents.showInfoDialog(&iw);
	};

	if(!learnedSpells.spells.empty())
	{
		MetaString text;
		text.appendLocalString(EMetaText::ADVOB_TXT, learnedSpells.spells.size() == 1 ? 184 : 188);
		text.replaceTextID(h->getNameTextID());
		sendInfoWindow(text, learnedSpells);
	}

	const auto wisdomTextID = wisdomBlockedSpells.spells.size() == 1 ? "core.advevent.108" : "vcmi.adventureMap.pandoraBox.insufficientWisdom";
	sendInfoWindow(MetaString::createFromTextID(wisdomTextID), wisdomBlockedSpells);

	const auto spellbookTextID = spellbookBlockedSpells.spells.size() == 1 ? "core.advevent.109" : "vcmi.adventureMap.pandoraBox.noSpellbook";
	sendInfoWindow(MetaString::createFromTextID(spellbookTextID), spellbookBlockedSpells);

	if(!visitInfo.reward.spells.empty() && learnedSpells.spells.empty() && wisdomBlockedSpells.spells.empty() && spellbookBlockedSpells.spells.empty())
	{
		Rewardable::Reward otherRewards = visitInfo.reward;
		otherRewards.spells.clear();
		std::vector<Component> otherComponents;
		otherRewards.loadComponents(otherComponents, h);
		if(otherComponents.empty())
			h->showInfoDialog(gameEvents, 15, 0, EInfoWindowMode::MODAL);
	}
}

void CGPandoraBox::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	BlockingDialog bd (true, false);
	bd.player = h->getOwner();
	bd.text.appendTextID("core.advevent.14");
	gameEvents.showBlockingDialog(&bd);
}

void CGPandoraBox::battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const
{
	if(result.winner == BattleSide::ATTACKER)
	{
		CRewardableObject::onHeroVisit(gameEvents, hero);
	}
}

void CGPandoraBox::blockingDialogAnswered(IGameEventCallback & gameEvents, const CGHeroInstance *hero, int32_t answer, const JsonNode & visitState) const
{
	// Only the question whether to open the box carries no state. A choice between rewards,
	// asked once the box is open, must not be taken for opening it again.
	if(!visitState.isNull())
	{
		CRewardableObject::blockingDialogAnswered(gameEvents, hero, answer, visitState);
		return;
	}

	if(answer)
	{
		if(stacksCount() > 0) //if pandora's box is protected by army
		{
			hero->showInfoDialog(gameEvents, 16, 0, EInfoWindowMode::MODAL);
			gameEvents.startBattle(hero, this); //grants things after battle
		}
		else if(getAvailableRewards(hero, Rewardable::EEventType::EVENT_FIRST_VISIT).empty())
		{
			hero->showInfoDialog(gameEvents, 15);
			gameEvents.removeObject(this, hero->getOwner());
		}
		else //if it gives something without battle
		{
			CRewardableObject::onHeroVisit(gameEvents, hero);
		}
	}
}

void CGPandoraBox::serializeJsonOptions(JsonSerializeFormat & handler)
{
	CRewardableObject::serializeJsonOptions(handler);
	
	handler.serializeStruct("guardMessage", message);
	handler.serializeString("scriptHandler", heroVisitScriptHandler);
	
	if(!handler.saving)
	{
		//backward compatibility for VCMI maps that use old Pandora Box format
		if(!handler.getCurrent()["guards"].Vector().empty())
			CCreatureSet::serializeJson(handler, "guards", 7);


		auto exists = [&handler](std::string keyword)
		{
			return !handler.getCurrent()[keyword].isNull();
		};

		bool isLegacy = false;

		if(exists("experience") || exists("mana") || exists("morale") || exists("luck") ||
		   exists("resources") || exists("primarySkills") || exists("artifacts") || exists("spells") ||
		   exists("creatures") || exists("secondarySkills"))
			isLegacy = true;
		
		Rewardable::VisitInfo vinfo;
		vinfo.visitType = Rewardable::EEventType::EVENT_FIRST_VISIT;
				
		handler.serializeInt("experience", vinfo.reward.heroExperience, 0);
		handler.serializeInt("mana", vinfo.reward.manaDiff, 0);
		
		int val = 0;
		handler.serializeInt("morale", val, 0);
		if(val)
			vinfo.reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::MORALE, BonusSource::OBJECT_INSTANCE, val, BonusSourceID(id)));
		
		handler.serializeInt("luck", val, 0);
		if(val)
			vinfo.reward.heroBonuses.push_back(std::make_shared<Bonus>(BonusDuration::ONE_BATTLE, BonusType::LUCK, BonusSource::OBJECT_INSTANCE, val, BonusSourceID(id)));
		
		vinfo.reward.resources.serializeJson(handler, "resources");
		{
			auto s = handler.enterStruct("primarySkills");
			for(int idx = 0; idx < vinfo.reward.primary.size(); idx ++)
				handler.serializeInt(NPrimarySkill::names[idx], vinfo.reward.primary[idx], 0);
		}
		
		handler.serializeIdArray("artifacts", vinfo.reward.grantedArtifacts);
		handler.serializeIdArray("spells", vinfo.reward.spells);
		handler.enterArray("creatures").serializeStruct(vinfo.reward.creatures);
		
		{
			auto s = handler.enterStruct("secondarySkills");
			for(const auto & p : handler.getCurrent().Struct())
			{
				const std::string skillName = p.first;
				const std::string levelId = p.second.String();
				
				const int rawId = SecondarySkill::decode(skillName);
				if(rawId < 0)
				{
					logGlobal->error("Invalid secondary skill %s", skillName);
					continue;
				}
				
				const int level = vstd::find_pos(NSecondarySkill::levels, levelId);
				if(level < 0)
				{
					logGlobal->error("Invalid secondary skill level %s", levelId);
					continue;
				}
				
				vinfo.reward.secondary[rawId] = level;
			}
		}

		if(isLegacy)
			configuration.info.push_back(vinfo);
	}
}

CGEvent::CGEvent(IGameInfoCallback * cb)
	: CGPandoraBox(cb)
	, availableFor(PlayerColor::ALL_PLAYERS().begin(), PlayerColor::ALL_PLAYERS().end())
{
}

void CGEvent::init()
{
	blockVisit = false;
	configuration.infoWindowType = EInfoWindowMode::MODAL;
	
	for(auto & i : configuration.info)
	{
		i.reward.removeObject = removeAfterVisit;
		if(!message.empty() && i.message.empty() && stacksCount() == 0)
			i.message = message;
	}
}

void CGEvent::battleFinished(IGameEventCallback & gameEvents, const CGHeroInstance *hero, const BattleResult &result) const
{
	if(result.winner == BattleSide::ATTACKER)
	{
		CRewardableObject::onHeroVisit(gameEvents, hero);
	}
	if(result.winner == BattleSide::NONE && removeAfterVisit)	//rewards are lost if therer is a draw and an event is not repeatable
	{
		gameEvents.removeObject(this, result.attacker);
	}
}

void CGEvent::configureInfoWindow(InfoWindow & infoWindow, const CGHeroInstance *, int) const
{
	infoWindow.journalInfo = ScenarioEventJournalInfo{visitablePos()};
}

bool CGEvent::isActivatableBy(const CGHeroInstance * h) const
{
	if(availableFor.count(h->tempOwner) == 0)
		return false;

	return cb->getPlayerSettings(h->tempOwner)->isControlledByHuman() ? humanActivate : computerActivate;
}

void CGEvent::onHeroVisit(IGameEventCallback & gameEvents, const CGHeroInstance * h) const
{
	if(isActivatableBy(h))
		activated(gameEvents, h);
}

void CGEvent::activated(IGameEventCallback & gameEvents, const CGHeroInstance * h ) const
{
	if(stacksCount() > 0)
	{
		InfoWindow iw;
		iw.player = h->tempOwner;
		if(!message.empty())
			iw.text = message;
		else
			iw.text.appendTextID("core.advevent.16");
		iw.journalInfo = ScenarioEventJournalInfo{visitablePos()};
		gameEvents.showInfoDialog(&iw);
		gameEvents.startBattle(h, this);
	}
	else
	{
		CRewardableObject::onHeroVisit(gameEvents, h);
	}
}

void CGEvent::serializeJsonOptions(JsonSerializeFormat & handler)
{
	CGPandoraBox::serializeJsonOptions(handler);

	handler.serializeBool("aIActivable", computerActivate, false);
	handler.serializeBool("humanActivable", humanActivate, true);
	handler.serializeBool("removeAfterVisit", removeAfterVisit, false);
	if (handler.saving || !handler.getCurrent()["availableFor"].isNull())
		handler.serializeIdArray("availableFor", availableFor); // else - keep default value
}
