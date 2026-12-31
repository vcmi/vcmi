/*
 * LuaMetaString.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */

#pragma once

#include <vcmi/scripting/ApiTags.h>

#include "SignatureOf.h"

class MetaString;

namespace scripting::api
{

/// One operation of LuaMetaString::steps: an append, or a replacement of a token when `token` is set
struct LuaMetaStringStep final : ApiSerializable<LuaMetaStringStep>
{
	static constexpr std::string_view luaName = "MetaStringStep";
	static constexpr std::string_view luaDescription =
		"One step of building a MetaString. Without `token`, appends the text of `textID`, the raw string `raw`, or a line break if `lineBreak` is set. "
		"With `token`, replaces its first occurrence in the text built so far by the text of `textID`, the number `number`, or the raw string `raw`.";

	std::string token;
	std::string textID;
	std::string raw;
	std::optional<int64_t> number;
	bool lineBreak = false;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("token",     token,     "Token to replace, such as `%DAMAGE` or `%d`. Empty for an append.");
		s("textID",    textID,    "Text ID to append or to replace the token with.");
		s("raw",       raw,       "Untranslated string to append or to replace the token with, such as a number range.");
		s("number",    number,    "Number to replace the token with.");
		s("lineBreak", lineBreak, "Appends a line break.");
	}
};

/// POD descriptor used by Lua scripts to build a MetaString.
struct LuaMetaString final : ApiSerializable<LuaMetaString>
{
	static constexpr std::string_view luaName = "MetaString";
	static constexpr std::string_view luaDescription =
		"Object for constructing strings with translation support. Supports appending text via `append` field and "
		"`replaceStrings` / `replaceNumbers` to fill the %s and %d placeholders. Used in all places that expect translatable string with formatting"
		"such as battle log and spell-problem messages. In case of multiplayer, string is translated on each client according to their language settings";

	std::vector<std::string> append;
	std::vector<std::string> replaceStrings;
	std::vector<int64_t>     replaceNumbers;
	std::vector<LuaMetaStringStep> steps;

	MetaString toMetaString() const;

	template<typename Serializer>
	void serializeScript(Serializer & s)
	{
		s("append",         append,         "Sequence of text-ID tokens to concatenate.");
		s("replaceStrings", replaceStrings, "Values that fill %s placeholders in the appended tokens, in order.");
		s("replaceNumbers", replaceNumbers, "Values that fill %d placeholders in the appended tokens, in order.");
		s("steps",          steps,          "Appends and token replacements applied in order after the other fields, for texts built from several parts.");
	}
};

}
