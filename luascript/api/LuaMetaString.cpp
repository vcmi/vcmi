/*
 * LuaMetaString.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"

#include "LuaMetaString.h"

#include "../../lib/texts/MetaString.h"

namespace scripting::api
{

MetaString LuaMetaString::toMetaString() const
{
	MetaString result;
	for(const auto & textID : append)
		result.appendTextID(textID);
	for(const auto & textID : replaceStrings)
		result.replaceTextID(textID);
	for(int64_t number : replaceNumbers)
		result.replaceNumber(number);

	for(const auto & step : steps)
	{
		if(step.token.empty())
		{
			if(step.lineBreak)
				result.appendEOL();
			else if(!step.raw.empty())
				result.appendRawString(step.raw);
			else
				result.appendTextID(step.textID);
		}
		else if(step.number)
			result.replaceTokenNumber(step.token, *step.number);
		else if(!step.raw.empty())
			result.replaceTokenRawString(step.token, step.raw);
		else
			result.replaceTokenTextID(step.token, step.textID);
	}
	return result;
}

}
