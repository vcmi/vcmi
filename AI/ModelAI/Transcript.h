/*
 * Transcript.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/json/JsonNode.h"

/// JSON lines file of one model player's calls and turns (VCMI_AI_TRANSCRIPTS_DIR, default the log
/// folder): prompts, replies, chosen actions and their results, latency, tokens and cost. Every line
/// is checked for the configured secrets, which are replaced by "[redacted]" before it is written.
/// Thread safe. AI/python/tests/mock_router.py --replay reads these files to replay a game for free.
class Transcript
{
	std::mutex mx;
	std::ofstream out;
	boost::filesystem::path filePath;
	std::vector<std::string> secrets;

public:
	/// Opens (appends to) <dir>/<file>; does nothing if the folder cannot be created
	bool open(const boost::filesystem::path & dir, const std::string & file, std::vector<std::string> secrets);
	bool isOpen() const { return out.is_open(); }
	const boost::filesystem::path & path() const { return filePath; }

	void write(const JsonNode & entry);

	/// Replaces every occurrence of each secret (8 characters or more) and of "Bearer <token>"
	static std::string redact(std::string text, const std::vector<std::string> & secrets);
};
