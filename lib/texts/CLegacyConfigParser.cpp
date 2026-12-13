/*
 * CLegacyConfigParser.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "CLegacyConfigParser.h"

#include "TextOperations.h"
#include "Languages.h"

#include "filesystem/Filesystem.h"
#include "../modding/CModHandler.h"

//Helper for string -> float conversion
class LocaleWithComma: public std::numpunct<char>
{
protected:
	char do_decimal_point() const override
	{
		return ',';
	}
};

CLegacyConfigParser::CLegacyConfigParser(const TextPath & resource, const CModHandler & modHandler, EFormat format)
{
	auto input = modHandler.getRootFilesystem().load(resource);
	fileEncoding = modHandler.findResourceEncoding(resource);

	auto [buffer, size] = input->readAll();
	std::string data(buffer.get(), buffer.get() + size);

	// line ends at CR, and byte after it (normally LF) is skipped. Bare LF is part of text
	std::vector<std::string> lines;
	size_t begin = 0;
	while (begin < data.size())
	{
		size_t end = std::min(data.find('\r', begin), data.size());
		lines.push_back(data.substr(begin, end - begin));
		begin = end + 2;
	}

	if (format == EFormat::SPREADSHEET)
	{
		for (const auto & line : lines)
		{
			std::vector<std::string> cells;
			boost::split(cells, line, boost::is_any_of("\t"));
			for (auto & cell : cells)
				cell = unquote(cell);
			rows.push_back(cells);
		}
		return;
	}

	size_t i = 0;
	while (i < lines.size())
	{
		size_t last = findStringEnd(lines, i);
		std::string text = lines[i];
		trimTrailingTabs(text);
		while (i < last)
			text += '\n' + lines[++i];
		trimTrailingTabs(text);
		rows.push_back({unquote(text)});
		++i;
	}
}

size_t CLegacyConfigParser::findStringEnd(const std::vector<std::string> & lines, size_t first)
{
	std::string text = lines[first];
	trimTrailingTabs(text);
	if (!text.starts_with('"') || hasClosingQuote(text))
		return first;

	// some localizations (Simplified Chinese, Polish) have quoted strings with CRLF line breaks, closed on next line with a quote
	// others (Traditional Chinese, Ukrainian) have strings without closing quote, so next quote may open another string instead
	size_t next = first + 1;
	while (next < lines.size() && lines[next].find('"') == std::string::npos)
		next++;

	if (next == lines.size())
		return first;

	std::string closing = lines[next];
	trimTrailingTabs(closing);
	if (closing.ends_with('"') && std::ranges::count(closing, '"') % 2 != 0)
		return next;
	return first;
}

std::string CLegacyConfigParser::unquote(std::string text)
{
	if (text.starts_with('"'))
	{
		text.erase(0, 1);
		if (hasClosingQuote(text))
			text.resize(text.find_last_not_of(' '));
	}

	// quote is escaped as "", but game reduces any sequence of quotes to a single one
	text.erase(std::unique(text.begin(), text.end(), [](char a, char b){ return a == '"' && b == '"'; }), text.end());
	return text;
}

bool CLegacyConfigParser::hasClosingQuote(const std::string & text)
{
	// some localizations (Ukrainian) have spaces after closing quote
	size_t last = text.find_last_not_of(' ');
	return last != std::string::npos && text[last] == '"';
}

void CLegacyConfigParser::trimTrailingTabs(std::string & text)
{
	// some files also have spaces in empty columns, e.g. "Spells\t\t  " in genrltxt.txt
	size_t tab = text.find('\t', text.find_last_not_of("\t ") + 1);
	if (tab != std::string::npos)
		text.resize(tab);
}

std::string CLegacyConfigParser::readRawString()
{
	if (row >= rows.size() || column >= rows[row].size())
		return {};
	return rows[row][column++];
}

std::string CLegacyConfigParser::readString()
{
	// do not convert strings that are already in ASCII - this will only slow down loading process
	std::string str = readRawString();
	if (TextOperations::isValidASCII(str))
		return str;
	return TextOperations::toUnicode(str, fileEncoding);
}

float CLegacyConfigParser::readNumber()
{
	std::string input = readRawString();

	std::istringstream stream(input);

	if(input.find(',') != std::string::npos) // code to handle conversion with comma as decimal separator
	{
		static const std::locale commaLocale(std::locale(), new LocaleWithComma());
		stream.imbue(commaLocale);
	}

	float result;
	if ( !(stream >> result) )
		return 0;
	return result;
}

bool CLegacyConfigParser::isNextEntryEmpty() const
{
	return row >= rows.size() || column >= rows[row].size() || rows[row][column].find_first_not_of(' ') == std::string::npos;
}

bool CLegacyConfigParser::endLine()
{
	column = 0;
	return ++row < rows.size();
}
