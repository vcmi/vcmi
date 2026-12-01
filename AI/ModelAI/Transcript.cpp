/*
 * Transcript.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "Transcript.h"

bool Transcript::open(const boost::filesystem::path & dir, const std::string & file, std::vector<std::string> secretValues)
{
	std::lock_guard lock(mx);
	secrets.clear();
	for(auto & secret : secretValues)
		if(secret.size() >= 8)
			secrets.push_back(std::move(secret));

	boost::system::error_code error;
	boost::filesystem::create_directories(dir, error);
	filePath = dir / file;
	out.open(filePath.string(), std::ios::app);
	return out.is_open();
}

void Transcript::write(const JsonNode & entry)
{
	std::lock_guard lock(mx);
	if(!out.is_open())
		return;
	// JsonWriter still breaks structs over lines; strings escape their own newlines and tabs, so
	// the raw ones are layout only and can go
	std::string line = entry.toCompactString();
	line.erase(std::remove_if(line.begin(), line.end(), [](char c){ return c == '\n' || c == '\r' || c == '\t'; }), line.end());
	out << redact(line, secrets) << '\n';
	out.flush();
}

std::string Transcript::redact(std::string text, const std::vector<std::string> & secrets)
{
	for(const auto & secret : secrets)
	{
		if(secret.size() < 8)
			continue;
		size_t pos = 0;
		while((pos = text.find(secret, pos)) != std::string::npos)
		{
			text.replace(pos, secret.size(), "[redacted]");
			pos += 10;
		}
	}
	// Authorization headers should never be here, but if one is, its token goes
	static const std::string bearer = "Bearer ";
	size_t pos = 0;
	while((pos = text.find(bearer, pos)) != std::string::npos)
	{
		size_t start = pos + bearer.size();
		size_t end = start;
		while(end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '-' || text[end] == '_' || text[end] == '.'))
			++end;
		if(end > start)
			text.replace(start, end - start, "[redacted]");
		pos = start + 1;
	}
	return text;
}
