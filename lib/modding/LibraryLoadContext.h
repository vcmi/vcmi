/*
 * LibraryLoadContext.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "ContentTypeHandler.h"
#include "IdentifierResolver.h"
#include "../json/JsonValidator.h"

class GameLibrary;
class ISimpleResourceLoader;

/// Level of checks of loaded content, set by "mods/validation" setting
enum class EContentValidation : int8_t
{
	OFF,
	BASIC,
	FULL
};

/// State of one library load, passed to all code that loads library content. Exists only while the library is loading
class DLL_LINKAGE LibraryLoadContext : boost::noncopyable
{
public:
	/// Library that is being loaded
	GameLibrary & lib;

	/// Root of the filesystem of the library, with all active mods mounted
	const ISimpleResourceLoader & filesystem;

	/// Resolves identifiers requested by loaded content once content of all mods is loaded
	DeferredIdentifierResolver resolver;

	/// Level of checks of loaded content
	const EContentValidation validation;

	/// Validates loaded content against json schemas
	JsonValidator validator;

	/// Content of all entity types, with json of all loaded mods
	CContentHandler content;

	/// Contents of all files that mods list in their mod.json, in the same layout as mod.json itself
	std::map<std::string, JsonNode> modContent;

	/// Checksums of files of every active mod
	std::map<std::string, uint32_t> modChecksums;

	/// Mods that have no issues found while loading their content
	std::set<std::string> validationPassed;

	/// Mods that list a file that does not exist in their filesystem
	std::set<std::string> modsWithMissingFiles;

	/// Loaded objects that will not be used, e.g. invalid ones. Kept alive since their identifier requests are only resolved at the end of the load
	std::vector<std::shared_ptr<const void>> discardedObjects;

	explicit LibraryLoadContext(GameLibrary & lib);
};
