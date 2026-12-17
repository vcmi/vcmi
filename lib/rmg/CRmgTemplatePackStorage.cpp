/*
 * CRmgTemplatePackStorage.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"

#include "CRmgTemplatePackStorage.h"
#include "CRmgTemplateStorage.h"

#include "../GameLibrary.h"
#include "../json/JsonNode.h"
#include "../modding/LibraryLoadContext.h"
#include "../texts/CGeneralTextHandler.h"
#include "../texts/TextIdentifier.h"

const std::string & CRmgTemplatePack::getId() const
{
	return id;
}

std::string CRmgTemplatePack::getNameTranslated() const
{
	if(nameTextID.empty() || !LIBRARY)
		return name;

	return LIBRARY->generaltexth->translate(nameTextID);
}

std::string CRmgTemplatePack::getDescriptionTranslated() const
{
	if(!declared && !members.empty())
		return members.front()->getDescriptionTranslated();

	if(description.empty() || descriptionTextID.empty() || !LIBRARY)
		return description;

	return LIBRARY->generaltexth->translate(descriptionTextID);
}

std::string CRmgTemplatePack::getDescriptionTextID() const
{
	if(!declared && !members.empty())
		return members.front()->getDescriptionTextID();

	return descriptionTextID;
}

const std::vector<const CRmgTemplate *> & CRmgTemplatePack::getTemplates() const
{
	return members;
}

bool CRmgTemplatePack::isDeclared() const
{
	return declared;
}

void CRmgTemplatePack::setId(const std::string & value)
{
	id = value;
}

void CRmgTemplatePack::setName(const std::string & value)
{
	name = value;
}

void CRmgTemplatePack::setDescription(const std::string & value)
{
	description = value;
}

void CRmgTemplatePack::setNameTextID(const std::string & value)
{
	nameTextID = value;
}

void CRmgTemplatePack::setDescriptionTextID(const std::string & value)
{
	descriptionTextID = value;
}

void CRmgTemplatePack::setDeclared(bool value)
{
	declared = value;
}

void CRmgTemplatePack::setTemplates(std::vector<const CRmgTemplate *> value)
{
	members = std::move(value);
}

void CRmgTemplatePack::addTemplate(const CRmgTemplate * value)
{
	if(value)
		members.push_back(value);
}

std::vector<JsonNode> CRmgTemplatePackStorage::loadLegacyData(LibraryLoadContext & context)
{
	return {};
}

void CRmgTemplatePackStorage::loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data, size_t index)
{
	loadObject(context, scope, name, data);
}

std::string CRmgTemplatePackStorage::resolveTemplateId(const std::string & scope, const std::string & reference) const
{
	if(reference.find(':') != std::string::npos)
		return reference;

	return scope + ":" + reference;
}

void CRmgTemplatePackStorage::loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data)
{
	const auto fullId = scope + ":" + name;
	auto pack = std::make_shared<CRmgTemplatePack>();
	pack->setId(fullId);
	pack->setDeclared(true);

	std::string packName = data["name"].String();
	if(packName.empty())
		packName = name;
	pack->setName(packName);

	const auto nameTextID = TextIdentifier("templatePack", boost::algorithm::replace_first_copy(fullId, ":", "."), "name").get();
	pack->setNameTextID(nameTextID);
	context.lib.generaltexth->registerString(scope, nameTextID, packName);

	const auto & descriptionNode = data["description"];
	if(!descriptionNode.String().empty())
	{
		pack->setDescription(descriptionNode.String());
		const auto descriptionTextID = TextIdentifier("templatePack", boost::algorithm::replace_first_copy(fullId, ":", "."), "description").get();
		pack->setDescriptionTextID(descriptionTextID);
		context.lib.generaltexth->registerString(scope, descriptionTextID, descriptionNode);
	}

	std::vector<std::string> references;
	int inlineIndex = 0;
	for(const auto & item : data["templates"].Vector())
	{
		if(item.isString())
		{
			references.push_back(item.String());
			continue;
		}

		if(!item.isStruct())
		{
			logMod->error("Mod '%s': template pack '%s' has a template entry that is not a string or an object", scope, name);
			continue;
		}

		++inlineIndex;
		const auto memberKey = name + "#" + std::to_string(inlineIndex);
		const auto displayName = packName + " " + std::to_string(inlineIndex);
		context.lib.tplh->loadObject(context, scope, memberKey, item, displayName);

		const auto * loaded = context.lib.tplh->getTemplate(scope + ":" + memberKey);
		if(!loaded)
			continue;

		pack->addTemplate(loaded);
		inlineTemplateIds.insert(loaded->getId());
	}

	if(!references.empty())
		pendingReferences[fullId] = std::move(references);

	packs[fullId] = std::move(pack);
}

void CRmgTemplatePackStorage::afterLoadFinalization(LibraryLoadContext & context)
{
	for(auto & [packId, references] : pendingReferences)
	{
		auto packIt = packs.find(packId);
		if(packIt == packs.end())
			continue;

		const auto colon = packId.find(':');
		const auto scope = colon == std::string::npos ? packId : packId.substr(0, colon);
		const auto packKey = colon == std::string::npos ? packId : packId.substr(colon + 1);

		for(const auto & reference : references)
		{
			const auto templateId = resolveTemplateId(scope, reference);
			const auto * templ = context.lib.tplh->getTemplate(templateId);
			if(!templ)
			{
				logMod->warn("Mod '%s': template pack '%s' lists unknown template '%s'", scope, packKey, reference);
				continue;
			}

			packIt->second->addTemplate(templ);
		}
	}
	pendingReferences.clear();

	std::vector<std::string> dropped;
	for(const auto & [packId, pack] : packs)
	{
		if(pack->getTemplates().empty())
		{
			const auto colon = packId.find(':');
			const auto scope = colon == std::string::npos ? packId : packId.substr(0, colon);
			const auto packKey = colon == std::string::npos ? packId : packId.substr(colon + 1);
			logMod->warn("Mod '%s': template pack '%s' has no templates and will not be loaded", scope, packKey);
			dropped.push_back(packId);
			continue;
		}

		if(context.lib.tplh->getTemplate(packId))
		{
			const auto colon = packId.find(':');
			const auto scope = colon == std::string::npos ? packId : packId.substr(0, colon);
			const auto packKey = colon == std::string::npos ? packId : packId.substr(colon + 1);
			logMod->error("Mod '%s': template pack '%s' has the same id as a template and will not be loaded", scope, packKey);
			dropped.push_back(packId);
		}
	}

	for(const auto & packId : dropped)
		packs.erase(packId);

	addImplicitPacks(context.lib);
}

void CRmgTemplatePackStorage::addImplicitPacks(const GameLibrary & library)
{
	for(const auto * templ : library.tplh->getTemplates())
	{
		if(inlineTemplateIds.count(templ->getId()))
			continue;

		if(packs.count(templ->getId()))
			continue;

		auto pack = std::make_shared<CRmgTemplatePack>();
		pack->setId(templ->getId());
		pack->setName(templ->getName());
		pack->setDescription(templ->getDescription());
		pack->setDeclared(false);
		pack->addTemplate(templ);
		packs[templ->getId()] = std::move(pack);
	}
}

const CRmgTemplatePack * CRmgTemplatePackStorage::getPack(const std::string & id) const
{
	auto it = packs.find(id);
	if(it == packs.end())
		return nullptr;
	return it->second.get();
}

std::vector<const CRmgTemplatePack *> CRmgTemplatePackStorage::getPacks() const
{
	std::vector<const CRmgTemplatePack *> result;
	result.reserve(packs.size());
	for(const auto & entry : packs)
		result.push_back(entry.second.get());
	return result;
}

bool CRmgTemplatePackStorage::isInlineMember(const CRmgTemplate * templ) const
{
	return templ && inlineTemplateIds.count(templ->getId());
}
