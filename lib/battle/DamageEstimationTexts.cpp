/*
 * DamageEstimationTexts.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "DamageEstimationTexts.h"

// the text of the token is complete before the next token is replaced, so its "%d" is the first one in the text
static void replacePlural(MetaString & text, const std::string & token, DamageRange amount, const std::string & baseTextID)
{
	text.replaceTokenTextID(token, amount.max == 1 ? baseTextID + ".1" : baseTextID);

	if(amount.min == amount.max)
		text.replaceTokenNumber("%d", amount.max);
	else
		text.replaceTokenRawString("%d", std::to_string(amount.min) + " - " + std::to_string(amount.max));
}

MetaString DamageEstimationTexts::plural(DamageRange amount, const std::string & baseTextID)
{
	MetaString text = MetaString::createFromRawString("%AMOUNT");
	replacePlural(text, "%AMOUNT", amount, baseTextID);
	return text;
}

MetaString DamageEstimationTexts::healthGain(int64_t amount, const std::string & baseTextID)
{
	const int64_t pluralIndex = amount > 3 ? 0 : std::clamp<int64_t>(amount, 1, 2);
	MetaString text = MetaString::createFromTextID(baseTextID + "." + std::to_string(pluralIndex));
	text.replaceTokenNumber("%d", amount);
	return text;
}
