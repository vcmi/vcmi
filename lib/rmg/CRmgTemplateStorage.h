/*
 * CRmgTemplateStorage.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include "../IHandlerBase.h"
#include "../int3.h"
#include "CRmgTemplate.h"

class JsonNode;

/// The CJsonRmgTemplateLoader loads templates from a JSON file.
class DLL_LINKAGE CRmgTemplateStorage : public IHandlerBase
{
public:
	CRmgTemplateStorage() = default;
	
	std::vector<JsonNode> loadLegacyData(LibraryLoadContext & context) override;

	/// loads single object into game. Scope is namespace of this object, same as name of source mod
	void loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data) override;
	void loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data, size_t index) override;
	/// Same as loadObject, with a display name other than the JSON key
	void loadObject(LibraryLoadContext & context, const std::string & scope, const std::string & name, const JsonNode & data, const std::string & displayName);

	void afterLoadFinalization(LibraryLoadContext & context) override;
	
	const CRmgTemplate* getTemplate(const std::string & templateName) const;
	std::vector<const CRmgTemplate *> getTemplates() const;

private:
	std::map<std::string, std::shared_ptr<CRmgTemplate>> templates;
};

