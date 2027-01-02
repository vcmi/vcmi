/*
 * CConfigHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CConfigHandler.h"

#include "filesystem/Filesystem.h"
#include "GameConstants.h"
#include "VCMIDirs.h"
#include "json/JsonUtils.h"
#include "json/JsonValidator.h"

SettingsStorage settings;
SettingsStorage persistentStorage;
SettingsStorage keyBindingsConfig;

/// Versions up to 1.8.0 saved complete key list, so their defaults that were changed since then would hide the new ones
static void dropRetiredKeyBindingDefaults(JsonNode & userConfig)
{
	const auto dropIfEqual = [&userConfig](const std::string & group, const std::string & key, const JsonNode & oldDefault)
	{
		// non-const operator[] would add null entries, which erase defaults on merge
		auto groupNode = userConfig.Struct().find(group);
		if(groupNode != userConfig.Struct().end() && groupNode->second.isStruct() && std::as_const(groupNode->second)[key] == oldDefault)
			groupNode->second.Struct().erase(key);
	};

	const auto parse = [](const std::string & text)
	{
		return JsonNode(text.data(), text.size(), "retired key binding");
	};

	dropIfEqual("keyboard", "adventureReplayTurn", parse("[]"));
	dropIfEqual("keyboard", "adventureExitWorldView", parse(R"([ "Escape", "Return", "Keypad Enter" ])"));
	dropIfEqual("keyboard", "globalOptions", parse(R"([ "O", "Escape" ])"));
	dropIfEqual("joystickButtons", "adventureExitWorldView", parse(R"([ "a", "b" ])"));
	dropIfEqual("joystickButtons", "battleAutocombatEnd", JsonNode("back"));
}

template<typename Accessor>
SettingsStorage::NodeAccessor<Accessor>::NodeAccessor(SettingsStorage & _parent, std::vector<std::string> _path):
	parent(_parent),
	path(std::move(_path))
{
}

template<typename Accessor>
SettingsStorage::NodeAccessor<Accessor> SettingsStorage::NodeAccessor<Accessor>::operator[](const std::string & nextNode) const
{
	std::vector<std::string> newPath = path;
	newPath.push_back(nextNode);
	return NodeAccessor(parent, newPath);
}

template<typename Accessor>
SettingsStorage::NodeAccessor<Accessor>::operator Accessor() const
{
	return Accessor(parent, path);
}

template<typename Accessor>
SettingsStorage::NodeAccessor<Accessor> SettingsStorage::NodeAccessor<Accessor>::operator () (std::vector<std::string> _path) const
{
	std::vector<std::string> newPath = path;
	newPath.insert( newPath.end(), _path.begin(), _path.end());
	return NodeAccessor(parent, newPath);
}

SettingsStorage::SettingsStorage():
	write(NodeAccessor<Settings>(*this, std::vector<std::string>() )),
	listen(NodeAccessor<SettingsListener>(*this, std::vector<std::string>() ))
{
}

SettingsStorage::~SettingsStorage()
{
	// hack for possible crash due to static destruction order (setting storage can be destroyed before all listeners have died)
	for(SettingsListener * listener : listeners)
		listener->terminate();
}

void SettingsStorage::init(const std::string & dataFilename, const std::string & schemaName)
{
	this->dataFilename = dataFilename;

	JsonPath confName = JsonPath::builtin(dataFilename);

	auto * userConfigs = CResourceHandler::get("config");

	// default values shipped with the game, if any
	defaults = JsonUtils::assembleFromFiles(confName.getOriginalName());
	// copy-assignment of JsonNode in this file triggers false -Wfree-nonheap-object in GCC 13 with old string ABI
	config = JsonNode(defaults);

	if (userConfigs->existsResource(confName))
	{
		const JsonNode storedConfig(confName, *userConfigs);
		JsonNode userConfig = storedConfig;

		// only files of older versions contain copies of defaults, in newer files the same value is a choice of the player
		if(dataFilename == "config/keyBindingsConfig.json" && JsonUtils::difference(userConfig, defaults) != userConfig)
			dropRetiredKeyBindingDefaults(userConfig);

		JsonUtils::merge(config, userConfig);

		// older versions saved copies of defaults, which would hide any later change of these defaults
		if(schemaName.empty() && storedConfig != getSavedConfig())
			invalidateNode(std::vector<std::string>());
	}
	else
	{
		// Probably new install. Create config file to save settings to
		userConfigs->createResource(dataFilename);
		if(schemaName.empty())
			invalidateNode(std::vector<std::string>());
	}

	if(!schemaName.empty())
	{
		JsonValidator validator;
		schema = JsonNode(validator.getSchema(schemaName));
		JsonUtils::maximize(config, schemaName);
		validator.validate(config, schemaName, "settings");
	}
}

void SettingsStorage::invalidateNode(const std::vector<std::string> &changedPath)
{
	for(SettingsListener * listener : listeners)
		listener->nodeInvalidated(changedPath);

	const JsonNode savedConf = getSavedConfig();

	// called from destructor of Settings, where an escaped exception terminates the application
	try
	{
		auto * userConfigs = CResourceHandler::get("config");
		const JsonPath confName = JsonPath::builtin(dataFilename);

		// config filesystem may have been recreated since init, e.g. by launcher when it looks for game data
		if(!userConfigs->existsResource(confName) && !userConfigs->createResource(dataFilename))
			throw std::runtime_error("Can not create file " + dataFilename);

		std::fstream file(userConfigs->getResourceName(confName)->c_str(), std::ofstream::out | std::ofstream::trunc);
		file << savedConf.toString() << std::flush;
		if(!file)
			throw std::runtime_error("Can not write to file " + dataFilename);
	}
	catch(const std::exception & e)
	{
		logGlobal->error("Failed to save settings: %s", e.what());
	}
}

JsonNode SettingsStorage::getSavedConfig() const
{
	JsonNode savedConf = config;
	savedConf.Struct().erase("session");
	if(!schema.isNull())
		JsonUtils::minimize(savedConf, schema);
	else
		savedConf = JsonUtils::difference(savedConf, defaults);

	if(savedConf.isNull())
		savedConf.Struct();
	return savedConf;
}

JsonNode & SettingsStorage::getNode(const std::vector<std::string> & path)
{
	JsonNode *node = &config;
	for(const std::string & value : path)
		node = &(*node)[value];

	return *node;
}

Settings SettingsStorage::get(const std::vector<std::string> & path)
{
	return Settings(*this, path);
}

const JsonNode & SettingsStorage::operator[](const std::string & value) const
{
	return config[value];
}

const JsonNode & SettingsStorage::toJsonNode() const
{
	return config;
}

SettingsListener::SettingsListener(SettingsStorage & _parent, std::vector<std::string> _path):
	parent(_parent),
	path(std::move(_path))
{
	parent.listeners.insert(this);
}

SettingsListener::SettingsListener(const SettingsListener &sl):
	parent(sl.parent),
	path(sl.path),
	callback(sl.callback)
{
	parent.listeners.insert(this);
}

void SettingsListener::terminate()
{
	wasTerminated = true;
}

SettingsListener::~SettingsListener()
{
	if (!wasTerminated)
		parent.listeners.erase(this);
}

void SettingsListener::nodeInvalidated(const std::vector<std::string> &changedPath)
{
	if (!callback)
		return;

	size_t min = std::min(path.size(), changedPath.size());
	size_t mismatch = std::mismatch(path.begin(), path.begin()+min, changedPath.begin()).first - path.begin();

	if (min == mismatch)
		callback(parent.getNode(path));
}

void SettingsListener::operator() (std::function<void(const JsonNode&)> _callback)
{
	callback = std::move(_callback);
}

Settings::Settings(SettingsStorage &_parent, const std::vector<std::string> &_path):
	parent(_parent),
	path(_path),
	node(_parent.getNode(_path)),
	copy(_parent.getNode(_path))
{
}

Settings::~Settings()
{
	if (node != copy)
		parent.invalidateNode(path);
}

JsonNode* Settings::operator -> ()
{
	return &node;
}

const JsonNode* Settings::operator ->() const
{
	return &node;
}

const JsonNode & Settings::operator[](const std::string & value) const
{
	return node[value];
}

JsonNode & Settings::operator[](const std::string & value)
{
	return node[value];
}

EDisplayMode getDisplayMode()
{
	if(!settings["video"]["fullscreen"].Bool())
		return EDisplayMode::WINDOWED;
	if(settings["video"]["fullscreenExclusive"].Bool())
		return EDisplayMode::FULLSCREEN_EXCLUSIVE;
	return EDisplayMode::FULLSCREEN;
}

void setDisplayMode(EDisplayMode mode)
{
	if(mode == EDisplayMode::WINDOWED)
	{
		Settings fullscreen = settings.write["video"]["fullscreen"];
		fullscreen->Bool() = false;
		return;
	}

	Settings fullscreenExclusive = settings.write["video"]["fullscreenExclusive"];
	fullscreenExclusive->Bool() = mode == EDisplayMode::FULLSCREEN_EXCLUSIVE;

	Settings fullscreen = settings.write["video"]["fullscreen"];
	fullscreen->Bool() = true;
}

void toggleFullscreenMode()
{
	Settings fullscreen = settings.write["video"]["fullscreen"];
	fullscreen->Bool() = !fullscreen->Bool();
}

// Force instantiation of the SettingsStorage::NodeAccessor class template.
// That way method definitions can sit in the cpp file
template struct SettingsStorage::NodeAccessor<SettingsListener>;
template struct SettingsStorage::NodeAccessor<Settings>;
