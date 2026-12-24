/*
 * JsonUtils.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#include "StdInc.h"
#include "JsonUtils.h"

#include "JsonValidator.h"
#include "../filesystem/Filesystem.h"

static std::optional<int> getIndexSafe(const JsonNode & node, const std::string & keyName)
{
	try {
		int index = std::stoi(keyName);
		if (index <= 0 || index > node.Vector().size())
			throw std::out_of_range("dummy");
		return index - 1; // 1-based index -> 0-based index
	}
	catch(const std::invalid_argument &)
	{
		logMod->warn("Failed to interpret key '%s' when replacing individual items in array. Expected 'appendItem', 'appendItems', 'modify@NUM' or 'insert@NUM", keyName);
		return std::nullopt;
	}
	catch(const std::out_of_range & )
	{
		logMod->warn("Failed to replace index when replacing individual items in array. Value '%s' does not exist in targeted array of %d items", keyName, node.Vector().size());
		return std::nullopt;
	}
};

static JsonNode getDefaultValue(const JsonNode & schema, std::string fieldName)
{
	const JsonNode & fieldProps = schema["properties"][fieldName];

#if defined(VCMI_IOS)
	if (!fieldProps["defaultIOS"].isNull())
		return fieldProps["defaultIOS"];
#elif defined(VCMI_ANDROID)
	if (!fieldProps["defaultAndroid"].isNull())
		return fieldProps["defaultAndroid"];
#elif defined(VCMI_WINDOWS)
	if (!fieldProps["defaultWindows"].isNull())
		return fieldProps["defaultWindows"];
#endif

#if !defined(VCMI_MOBILE)
	if (!fieldProps["defaultDesktop"].isNull())
		return fieldProps["defaultDesktop"];
#endif
	return fieldProps["default"];
}

static void eraseOptionalNodes(JsonNode & node, const JsonNode & schema)
{
	assert(schema["type"].String() == "object");

	std::set<std::string> foundEntries;

	for(const auto & entry : schema["required"].Vector())
		foundEntries.insert(entry.String());

	vstd::erase_if(node.Struct(), [&foundEntries](const auto & structEntry){
		return !vstd::contains(foundEntries, structEntry.first);
	});
}

static void minimizeNode(JsonNode & node, const JsonNode & schema)
{
	if (schema["type"].String() != "object")
		return;

	for(const auto & entry : schema["required"].Vector())
	{
		const std::string & name = entry.String();
		minimizeNode(node[name], schema["properties"][name]);

		if (vstd::contains(node.Struct(), name) && node[name] == getDefaultValue(schema, name))
			node.Struct().erase(name);
	}
	eraseOptionalNodes(node, schema);
}

static void maximizeNode(JsonNode & node, const JsonNode & schema, JsonValidator & validator)
{
	// "required" entry can only be found in object/struct
	if (schema["type"].String() != "object")
		return;

	// check all required entries that have default version
	for(const auto & entry : schema["required"].Vector())
	{
		const std::string & name = entry.String();
		const JsonNode & fieldSchema = schema["properties"][name];
		const JsonNode defaultValue = getDefaultValue(schema, name);
		JsonNode & field = node[name];
		const bool expectsObject = fieldSchema["type"].String() == "object";

		// objects are checked field by field by the recursion below, so one bad field does not reset all of them
		if (!field.isNull() && !(expectsObject && field.isStruct()) && !validator.check(fieldSchema, field).empty())
		{
			// e.g. a removed AI name left in config of an older version
			if (!defaultValue.isNull() || expectsObject)
			{
				logGlobal->warn("Invalid value of '%s': %s, replacing it with default", name, field.toCompactString());
				field = defaultValue;
			}
		}

		if (field.isNull() && !defaultValue.isNull())
			field = defaultValue;

		maximizeNode(field, fieldSchema, validator);
	}

	eraseOptionalNodes(node, schema);
}

void JsonUtils::minimize(JsonNode & node, const JsonNode & schema)
{
	minimizeNode(node, schema);
}

void JsonUtils::maximize(JsonNode & node, const std::string & schemaName)
{
	JsonValidator validator;
	// local "$ref"s of the schema are resolved against the schema on top of this stack
	validator.usedSchemas.push_back(schemaName);
	maximizeNode(node, validator.getSchema(schemaName), validator);
}

void JsonUtils::merge(JsonNode & dest, JsonNode & source, bool ignoreOverride, bool copyMeta)
{
	if (dest.getType() == JsonNode::JsonType::DATA_NULL)
	{
		std::swap(dest, source);
		return;
	}

	switch (source.getType())
	{
		case JsonNode::JsonType::DATA_NULL:
		{
			dest.clear();
			break;
		}
		case JsonNode::JsonType::DATA_BOOL:
		case JsonNode::JsonType::DATA_FLOAT:
		case JsonNode::JsonType::DATA_INTEGER:
		case JsonNode::JsonType::DATA_STRING:
		case JsonNode::JsonType::DATA_VECTOR:
		{
			std::swap(dest, source);
			break;
		}
		case JsonNode::JsonType::DATA_STRUCT:
		{
			if(!ignoreOverride && source.getOverrideFlag())
			{
				std::swap(dest, source);
			}
			else
			{
				if (copyMeta)
					dest.setModScope(source.getModScope(), false);

				if (dest.isStruct())
				{
					//recursively merge all entries from struct
					for(auto & node : source.Struct())
						merge(dest[node.first], node.second, ignoreOverride);
					break;
				}
				if (dest.isVector())
				{
					for(auto & node : source.Struct())
					{
						if (node.first == "append")
						{
							dest.Vector().push_back(std::move(node.second));
						}
						else if (node.first == "appendItems")
						{
							assert(node.second.isVector());
							auto& srcVec = node.second.Vector();
							std::move(srcVec.begin(), srcVec.end(), std::back_inserter(dest.Vector()));
						}
						else if (boost::algorithm::starts_with(node.first, "insert@"))
						{
							constexpr int numberPosition = std::char_traits<char>::length("insert@");
							auto index = getIndexSafe(dest, node.first.substr(numberPosition));
							if (index)
								dest.Vector().insert(dest.Vector().begin() + index.value(), std::move(node.second));
						}
						else if (boost::algorithm::starts_with(node.first, "modify@"))
						{
							constexpr int numberPosition = std::char_traits<char>::length("modify@");
							auto index = getIndexSafe(dest,	node.first.substr(numberPosition));
							if (index)
								merge(dest.Vector().at(index.value()), node.second, ignoreOverride);
						}
					}
					break;
				}
				assert(false);
			}
		}
	}
}

void JsonUtils::mergeCopy(JsonNode & dest, JsonNode source, bool ignoreOverride, bool copyMeta)
{
	// uses copy created in stack to safely merge two nodes
	merge(dest, source, ignoreOverride, copyMeta);
}

void JsonUtils::inherit(JsonNode & descendant, const JsonNode & base)
{
	JsonNode inheritedNode(base);
	merge(inheritedNode, descendant, true, true);
	std::swap(descendant, inheritedNode);
}

JsonNode JsonUtils::difference(const JsonNode & node, const JsonNode & base)
{
	if(!node.isStruct() || !base.isStruct())
		return node == base ? JsonNode() : node;

	JsonNode result;
	for(const auto & [key, entry] : node.Struct())
	{
		JsonNode entryDifference = base.Struct().count(key) ? difference(entry, base[key]) : entry;
		if(!entryDifference.isNull())
			result[key] = entryDifference;
	}
	return result;
}

JsonNode JsonUtils::assembleFromFiles(const std::string & filename)
{
	return assembleFromFiles(*CResourceHandler::get(), filename);
}

JsonNode JsonUtils::assembleFromFiles(const ISimpleResourceLoader & filesystem, const std::string & filename)
{
	JsonNode result;
	JsonPath resID = JsonPath::builtinTODO(filename);

	for(auto & loader : filesystem.getResourcesWithName(resID))
	{
		auto textData = loader->load(resID)->readAll();
		JsonNode section(reinterpret_cast<std::byte *>(textData.first.get()), textData.second, resID.getName());
		merge(result, section);
	}
	return result;
}

void JsonUtils::detectConflicts(JsonNode & result, const JsonNode & left, const JsonNode & right, const std::string & keyName)
{
	assert(!left.getModScope().empty());
	assert(!right.getModScope().empty());

	switch (left.getType())
	{
		case JsonNode::JsonType::DATA_NULL:
		case JsonNode::JsonType::DATA_BOOL:
		case JsonNode::JsonType::DATA_FLOAT:
		case JsonNode::JsonType::DATA_INTEGER:
		case JsonNode::JsonType::DATA_STRING:
		{
			//result[keyName][left.getModScope()] = left;
			result[keyName][right.getModScope()] = right;
			return;
		}
		case JsonNode::JsonType::DATA_VECTOR:
		{
			if (right.isStruct())
			{
				for(const auto & node : right.Struct())
				{
					if (boost::algorithm::starts_with(node.first, "modify@"))
					{
						constexpr int numberPosition = std::char_traits<char>::length("modify@");
						auto index = getIndexSafe(left, node.first.substr(numberPosition));
						if (index)
							detectConflicts(result, left[*index], node.second, keyName + "/" + node.first.substr(numberPosition));
					}
				}
			}
			else
			{
				// NOTE: comparing vectors as whole - since merge will overwrite it in its entirety
			//	result[keyName][left.getModScope()] = left;
				result[keyName][right.getModScope()] = right;
			}
			return;
		}
		case JsonNode::JsonType::DATA_STRUCT:
		{
			// e.g. mod replaces struct with value in older format - merge overwrites it entirely
			if (!right.isStruct())
			{
				result[keyName][right.getModScope()] = right;
				return;
			}

			for(const auto & node : left.Struct())
				if (!right[node.first].isNull())
					detectConflicts(result, node.second, right[node.first], keyName + "/" + node.first);
		}
	}
}
