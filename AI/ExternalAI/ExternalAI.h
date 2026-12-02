/*
 * ExternalAI.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../AICore/CoreAdventureAI.h"

/// Adventure AI that hands every adventure-map decision to an external process.
///
/// The process listens on a TCP port on localhost (constructor argument, else env
/// VCMI_EXTERNAL_AI_PORT, default 7777). Messages are one JSON object per line in both directions.
/// Messages that need a reply: hello -> config, state -> action, question -> answer, battle -> battle action.
/// Notifications (no reply): game_over, battle_end.
/// The config reply decides whether battles and dialogs go to the process or are handled
/// here (battles by the configured combat AI, dialogs with default answers).
/// Seeing, acting and waiting for the server are done by AICore; this class is only the socket.
class DLL_EXPORT ExternalAI : public AICore::CoreAdventureAI
{
	struct Connection;
	std::unique_ptr<Connection> connection;
	int port;

	std::mutex sendMutex;
	std::mutex conversationMutex; ///< held for a whole request/reply exchange

	// What the controller asked to handle itself (config reply to hello)
	bool externalBattles = false;
	bool externalDialogs = false;

	void connectToController();
	void sendMessage(const JsonNode & message);
	JsonNode receiveMessage();
	JsonNode exchange(const JsonNode & message);

protected:
	std::string aiName() const override;
	void onGameStart() override;
	JsonNode chooseAction(const JsonNode & state) override;
	bool controlsDialogs() const override;
	JsonNode answerQuestion(const JsonNode & question) override;
	bool controlsBattles() const override;
	JsonNode chooseBattleAction(const JsonNode & battle) override;
	void notify(const JsonNode & message) override;
	void interrupt() override;

public:
	/// port: TCP port of the controller; 0 reads VCMI_EXTERNAL_AI_PORT (default 7777)
	explicit ExternalAI(int port = 0);
	~ExternalAI() override;
};
