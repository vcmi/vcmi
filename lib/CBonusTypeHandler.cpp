/*
 * CBonusTypeHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#define INSTANTIATE_CBonusTypeHandler_HERE

#include "CBonusTypeHandler.h"

#include "filesystem/Filesystem.h"

#include "CCreatureHandler.h"
#include <vcmi/Creature.h>
#include <vcmi/spells/Spell.h>
#include "bonuses/BonusMigration.h"
#include "bonuses/BonusParameters.h"
#include "scripting/ScriptService.h"
#include "GameConstants.h"
#include "GameLibrary.h"
#include "modding/ModScope.h"
#include "modding/LibraryLoadContext.h"
#include "texts/CGeneralTextHandler.h"
#include "json/JsonUtils.h"
#include "spells/CSpellHandler.h"

///CBonusType

std::string CBonusType::getDescriptionTextID() const
{
	return TextIdentifier( "core", "bonus", identifier, "description").get();
}

///CBonusTypeHandler

namespace
{
using RenamedBonusType = std::pair<std::string_view, BonusType>;

/// Former names of built-in bonus types, accepted both in bonuses and in patches of these bonus types
// MOD COMPATIBILITY: remove after 1.8 release - name used before the release, also reported by bonus schema
constexpr std::array<RenamedBonusType, 1> renamedBonusTypes = {{
	{ "COMBAT_EVENT_TRIGGER", BonusType::BATTLE_EVENT_TRIGGER },
}};
}

CBonusTypeHandler::CBonusTypeHandler(LibraryLoadContext & context)
{
	//register predefined bonus types

	// MOD COMPATIBILITY FOR 1.6
	registerObject(context, ModScope::scopeBuiltin(), "bonus", "FEAR", JsonNode(), 0);
	registerObject(context, ModScope::scopeBuiltin(), "bonus", "FEARLESS", JsonNode(), 0);

#define BONUS_NAME(x) { #x },
	builtinBonusNames = {
		BONUS_LIST
	};
#undef BONUS_NAME

	for (int i = 0; i < builtinBonusNames.size(); ++i)
		bonusTypes.push_back(std::make_shared<CBonusType>());

	for (int i = 0; i < builtinBonusNames.size(); ++i)
		registerObject(context, ModScope::scopeBuiltin(), "bonus", builtinBonusNames[i], JsonNode(), i);

	for(const auto & [formerName, bonus] : renamedBonusTypes)
		registerObject(context, ModScope::scopeBuiltin(), "bonus", std::string(formerName), JsonNode(), vstd::to_underlying(bonus));
}

CBonusTypeHandler::~CBonusTypeHandler() = default;

std::string CBonusTypeHandler::bonusToString(const std::shared_ptr<Bonus> & bonus, const IBonusBearer * bearer) const
{
	if(!bearer)
		throw std::runtime_error("CBonusTypeHandler::bonusToString: invalid bonus system node!"); 

	return bonusToString(bonus, bearer->valOfBonuses(bonus->type, bonus->subtype));
}

std::string CBonusTypeHandler::bonusToString(const std::shared_ptr<Bonus> & bonus) const
{
	return bonusToString(bonus, bonus->val);
}

/// A json key on its own can name a creature and a spell at once, and an ordinary string parameter
/// must not be mistaken for either, so what a parameter denotes is taken from its schema rather
/// than guessed by asking every service in turn.
std::string CBonusTypeHandler::describeParameter(const JsonNode & value, const std::string & entityType) const
{
	if(entityType == "creature")
		if(const auto * creature = LIBRARY->creatures()->getByName(value.String()))
			return creature->getNamePluralTranslated();

	if(entityType == "spell")
		if(const auto * spell = LIBRARY->spells()->getByName(value.String()))
			return spell->getNameTranslated();

	return value.toCompactString();
}

std::string CBonusTypeHandler::battleEventToString(const std::shared_ptr<Bonus> & bonus, int bonusValue) const
{
	ScriptID scriptID = bonus->subtype.as<ScriptID>();

	// content declaring a script that does not exist - reported on load, and there is nothing to describe
	if(!scriptID.hasValue())
		return "";

	const ScriptTypeDescription & script = LIBRARY->scriptTypes()->getById(scriptID);

	// only a battle event script is required to describe itself, and only one of those belongs here
	if(script.descriptionTextID.empty())
		return "";

	std::string text = LIBRARY->generaltexth->translate(script.descriptionTextID);

	boost::algorithm::replace_all(text, "${val}", std::to_string(bonusValue));

	// besides the magnitude, script parameters are named, so the description refers to them by name
	if(bonus->parameters)
	{
		const JsonNode & properties = script.parametersSchema["properties"];

		for(const auto & parameter : bonus->parameters->toCustom<JsonNode>().Struct())
		{
			const std::string & entityType = properties[parameter.first]["entity"].String();

			boost::algorithm::replace_all(text, "${" + parameter.first + "}", describeParameter(parameter.second, entityType));
		}
	}

	return text;
}

std::string CBonusTypeHandler::bonusToString(const std::shared_ptr<Bonus> & bonus, int bonusValue) const
{
	// a scripted ability is described by its script - the bonus type is shared by all of them,
	// so the type-level description and its hidden flag can not say anything useful here
	if(bonus->type == BonusType::BATTLE_EVENT_TRIGGER)
		return battleEventToString(bonus, bonusValue);

	const CBonusType & bt = *bonusTypes.at(vstd::to_underlying(bonus->type));
	if(bt.hidden)
		return "";

	std::string textID = bt.getDescriptionTextID();
	std::string text = LIBRARY->generaltexth->translate(textID);

	auto subtype = bonus->subtype.getNum();
	if (bt.subtypeDescriptions.count(subtype))
	{
		std::string fullTextID = textID + '.' + bt.subtypeDescriptions.at(subtype);
		text = LIBRARY->generaltexth->translate(fullTextID);
	}
	else if (bt.valueDescriptions.count(bonusValue))
	{
		std::string fullTextID = textID + '.' + bt.valueDescriptions.at(bonusValue);
		text = LIBRARY->generaltexth->translate(fullTextID);
	}

	if (text.find("${val}") != std::string::npos)
		boost::algorithm::replace_all(text, "${val}", std::to_string(bonusValue));

	if (text.find("${subtype.creature}") != std::string::npos && bonus->subtype.as<CreatureID>().hasValue())
		boost::algorithm::replace_all(text, "${subtype.creature}", bonus->subtype.as<CreatureID>().toCreature()->getNamePluralTranslated());

	if (text.find("${subtype.spell}") != std::string::npos && bonus->subtype.as<SpellID>().hasValue())
		boost::algorithm::replace_all(text, "${subtype.spell}", bonus->subtype.as<SpellID>().toSpell()->getNameTranslated());

	return text;
}

ImagePath CBonusTypeHandler::bonusToGraphics(const std::shared_ptr<Bonus> & bonus) const
{
	const CBonusType & bt = *bonusTypes.at(vstd::to_underlying(bonus->type));

	if (bonus->type == BonusType::SPELL_IMMUNITY && bonus->subtype.as<SpellID>().hasValue())
	{
		const CSpell * sp = bonus->subtype.as<SpellID>().toSpell();
		return sp->getIconImmune();
	}

	if (bt.subtypeIcons.count(bonus->subtype.getNum()))
		return bt.subtypeIcons.at(bonus->subtype.getNum());

	if (bt.valueIcons.count(bonus->val))
		return bt.valueIcons.at(bonus->val);

	return bt.icon;
}

std::vector<JsonNode> CBonusTypeHandler::loadLegacyData(LibraryLoadContext & context)
{
	return {};
}

void CBonusTypeHandler::loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data)
{
	const auto renamed = std::ranges::find(renamedBonusTypes, name, &RenamedBonusType::first);
	if (renamed != renamedBonusTypes.end())
	{
		const std::string & currentName = builtinBonusNames.at(vstd::to_underlying(renamed->second));
		logMod->warn("Mod '%s': bonus type %s was renamed to %s, which is now patched instead", scope, name, currentName);
		loadObject(context, ModScope::scopeBuiltin(), currentName, data);
		return;
	}

	// otherwise a mod that edits text or icon of a converted ability would silently add an unused bonus type of the same name
	std::string_view script = BonusMigration::retiredAbilityScript(name);
	if (!script.empty())
	{
		logMod->error("Mod '%s': bonus type %s was converted to battle event script '%s' and can not be edited. Edit 'core:BATTLE_EVENT_TRIGGER' with subtype 'script.%s' in its 'subtypeIcons' and 'subtypeDescriptions' instead", scope, name, script, script);
		return;
	}

	if (vstd::contains(builtinBonusNames, name))
	{
		if (scope != ModScope::scopeBuiltin())
		{
			logMod->error("Mod '%s': bonus type %s already exists. Use 'core:%s' to edit it", scope, name, name);
			return;
		}

		//h3 bonus
		BonusType bonus = static_cast<BonusType>(vstd::find_pos(builtinBonusNames, name));
		CBonusType & bt =*bonusTypes.at(vstd::to_underlying(bonus));
		loadItem(context, data, bt, name);
		logBonus->trace("Loaded bonus type %s", name);
	}
	else
	{
		// new bonus
		registerObject(context, scope, "bonus", name, data, bonusTypes.size());
		bonusTypes.push_back(std::make_shared<CBonusType>());
		loadItem(context, data, *bonusTypes.back(), name);
		logBonus->trace("New bonus type %s", name);
	}
}

void CBonusTypeHandler::loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data, size_t index)
{
	assert(0);
}

void CBonusTypeHandler::loadItem(LibraryLoadContext & context, const JsonNode & source, CBonusType & dest, const std::string & name) const
{
	dest.identifier = name;
	dest.hidden = source["hidden"].Bool(); //Null -> false
	dest.creatureNature = source["creatureNature"].Bool(); //Null -> false
	dest.blockDescriptionPropagation = source["blockDescriptionPropagation"].Bool(); //Null -> false

	if (!dest.hidden)
		context.lib.generaltexth->registerString( "vcmi", dest.getDescriptionTextID(), source["description"]);

	const JsonNode & graphics = source["graphics"];

	if(!graphics.isNull())
		dest.icon = ImagePath::fromJson(graphics["icon"]);

	for (const auto & additionalIcon : graphics["subtypeIcons"].Struct())
	{
		auto path = ImagePath::fromJson(additionalIcon.second);
		context.resolver.requestIdentifier(additionalIcon.second.getModScope(), additionalIcon.first, [&dest, path](int32_t index)
		{
			dest.subtypeIcons[index] = path;
		});
	}

	for (const auto & additionalIcon : graphics["valueIcons"].Struct())
	{
		auto path = ImagePath::fromJson(additionalIcon.second);
		int value = std::stoi(additionalIcon.first);
		dest.valueIcons[value] = path;
	}

	for (const auto & additionalDescription : source["subtypeDescriptions"].Struct())
	{
		context.lib.generaltexth->registerString( "vcmi", dest.getDescriptionTextID() + "." + additionalDescription.first, additionalDescription.second);
		auto stringID = additionalDescription.first;
		context.resolver.requestIdentifier(additionalDescription.second.getModScope(), additionalDescription.first, [&dest, stringID](int32_t index)
		{
			dest.subtypeDescriptions[index] = stringID;
		});
	}

	for (const auto & additionalDescription : source["valueDescriptions"].Struct())
	{
		context.lib.generaltexth->registerString( "vcmi", dest.getDescriptionTextID() + "." + additionalDescription.first, additionalDescription.second);
		auto stringID = additionalDescription.first;
		int value = std::stoi(additionalDescription.first);
		dest.valueDescriptions[value] = stringID;
	}
}

const std::string & CBonusTypeHandler::bonusToString(BonusType bonus) const
{
	return bonusTypes.at(static_cast<int>(bonus))->identifier;
}

bool CBonusTypeHandler::isCreatureNatureBonus(BonusType bonus) const
{
	return bonusTypes.at(static_cast<int>(bonus))->creatureNature;
}

bool CBonusTypeHandler::shouldPropagateDescription(BonusType bonus) const
{
	return !bonusTypes.at(static_cast<int>(bonus))->blockDescriptionPropagation;
}


std::vector<BonusType> CBonusTypeHandler::getAllObjets() const
{
	std::vector<BonusType> ret;
	for (int i = 0; i < bonusTypes.size(); ++i)
		ret.push_back(static_cast<BonusType>(i));

	return ret;
}
