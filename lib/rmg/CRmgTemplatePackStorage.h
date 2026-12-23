/*
 * CRmgTemplatePackStorage.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "../IHandlerBase.h"
#include "CRmgTemplate.h"

#include <map>
#include <set>

class JsonNode;
class GameLibrary;

class DLL_LINKAGE CRmgTemplatePack
{
public:
	CRmgTemplatePack() = default;

	const std::string & getId() const;
	std::string getNameTranslated() const;
	std::string getDescriptionTranslated() const;
	std::string getDescriptionTextID() const;
	const std::vector<const CRmgTemplate *> & getTemplates() const;
	/// False for the single-template pack made for a template
	bool isDeclared() const;

	void setId(const std::string & value);
	void setName(const std::string & value);
	void setDescription(const std::string & value);
	void setNameTextID(const std::string & value);
	void setDescriptionTextID(const std::string & value);
	void setDeclared(bool value);
	void setTemplates(std::vector<const CRmgTemplate *> value);
	void addTemplate(const CRmgTemplate * value);

private:
	std::string id;
	std::string name;
	std::string description;
	std::string nameTextID;
	std::string descriptionTextID;
	std::vector<const CRmgTemplate *> members;
	bool declared = true;
};

class DLL_LINKAGE CRmgTemplatePackStorage : public IHandlerBase
{
public:
	CRmgTemplatePackStorage() = default;

	std::vector<JsonNode> loadLegacyData(LibraryLoadContext & context) override;
	void loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data) override;
	void loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data, size_t index) override;
	void afterLoadFinalization(LibraryLoadContext & context) override;

	const CRmgTemplatePack * getPack(const std::string & id) const;
	/// Declared packs plus the implicit single-template packs
	std::vector<const CRmgTemplatePack *> getPacks() const;
	bool isInlineMember(const CRmgTemplate * templ) const;

private:
	std::map<std::string, std::shared_ptr<CRmgTemplatePack>> packs;
	std::map<std::string, std::vector<std::string>> pendingReferences;
	std::set<std::string> inlineTemplateIds;

	void resolvePendingReferences(const GameLibrary & library);
	void dropInvalidPacks(const GameLibrary & library);
	void addImplicitPacks(const GameLibrary & library);
	std::string resolveTemplateId(const std::string & scope, const std::string & reference) const;
};
