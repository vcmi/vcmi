/*
 * CLegacyConfigParser.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "filesystem/ResourcePath.h"

class CModHandler;

/// Parser for text files from H3, which are either lists of strings, one per line, or spreadsheets with tab-separated cells
class CLegacyConfigParser
{
public:
	enum class EFormat
	{
		TEXT, ///< one string per line, such as genrltxt.txt
		SPREADSHEET ///< tab-separated cells, such as crtraits.txt
	};

private:
	std::string fileEncoding;

	std::vector<std::vector<std::string>> rows;
	size_t row = 0;
	size_t column = 0;

	/// returns index of last line of a string that starts at line 'first'
	static size_t findStringEnd(const std::vector<std::string> & lines, size_t first);

	/// removes enclosing quotes and quote escaping
	static std::string unquote(std::string text);

	/// returns true if text ends with a quote, ignoring spaces after it
	static bool hasClosingQuote(const std::string & text);

	/// removes tabs left at the end of line by empty spreadsheet columns
	static void trimTrailingTabs(std::string & text);

	/// reads "raw" string without encoding conversion
	std::string readRawString();

public:
	/// read one entry from current line. Return ""/0 if end of line reached
	std::string readString();
	float readNumber();

	template <typename numeric>
	std::vector<numeric> readNumArray(size_t size)
	{
		std::vector<numeric> ret;
		ret.reserve(size);
		while (size--)
			ret.push_back(readNumber());
		return ret;
	}

	/// returns true if next entry is empty
	bool isNextEntryEmpty() const;

	/// end current line
	bool endLine();

	CLegacyConfigParser(const TextPath & URI, const CModHandler & modHandler, EFormat format);
};
