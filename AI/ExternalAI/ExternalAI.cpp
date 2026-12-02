/*
 * ExternalAI.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ExternalAI.h"

#include "../AICore/AICoreJson.h"

#include "../../lib/callback/CCallback.h"

#include <boost/asio.hpp>

/// Blocking TCP connection to the controller (boost::asio, so it builds on every platform)
struct ExternalAI::Connection
{
	boost::asio::io_context io;
	boost::asio::ip::tcp::socket socket{io};
	boost::asio::streambuf readBuffer;
	std::atomic<bool> open{false};

	/// Shuts the socket down, which also unblocks a read waiting on another thread
	void shutdown()
	{
		open = false;
		boost::system::error_code ec;
		socket.shutdown(boost::asio::ip::tcp::socket::shutdown_both, ec);
	}
};

ExternalAI::ExternalAI(int port)
	: connection(std::make_unique<Connection>())
	, port(port)
{
	if(this->port <= 0)
	{
		const char * portEnv = std::getenv("VCMI_EXTERNAL_AI_PORT");
		this->port = portEnv ? std::atoi(portEnv) : 7777;
	}
}

ExternalAI::~ExternalAI()
{
	finish();
	boost::system::error_code ec;
	connection->socket.close(ec);
}

std::string ExternalAI::aiName() const
{
	return "ExternalAI";
}

// ---------------------------------------------------------------------------
// Connection

void ExternalAI::connectToController()
{
	using boost::asio::ip::tcp;
	const tcp::endpoint endpoint(boost::asio::ip::address_v4::loopback(), static_cast<unsigned short>(port));

	// The controller may still be starting; retry for up to ~10 s
	for(int attempt = 0;; ++attempt)
	{
		boost::system::error_code ec;
		if(connection->socket.is_open())
			connection->socket.close(ec);
		connection->socket.connect(endpoint, ec);
		if(!ec)
			break;
		if(attempt >= 100)
			throw std::runtime_error("ExternalAI: cannot connect to controller on port " + std::to_string(port));
		std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}

	boost::system::error_code ec;
	connection->socket.set_option(tcp::no_delay(true), ec);
	connection->open = true;
	logAi->info("ExternalAI: player %s connected to controller on port %d", playerID.toString(), port);
}

void ExternalAI::sendMessage(const JsonNode & message)
{
	std::lock_guard lock(sendMutex);
	if(!connection->open)
		return;

	std::string line = AICore::toJsonLine(message) + "\n";
	boost::system::error_code ec;
	boost::asio::write(connection->socket, boost::asio::buffer(line), ec);
	if(ec)
	{
		logAi->error("ExternalAI: lost connection to controller while sending");
		connection->shutdown();
	}
}

JsonNode ExternalAI::receiveMessage()
{
	while(true)
	{
		if(!connection->open && connection->readBuffer.size() == 0)
			return JsonNode();

		boost::system::error_code ec;
		boost::asio::read_until(connection->socket, connection->readBuffer, '\n', ec);
		if(ec && connection->readBuffer.size() == 0)
		{
			if(connection->open)
				logAi->error("ExternalAI: controller closed the connection");
			connection->shutdown();
			return JsonNode();
		}

		std::istream stream(&connection->readBuffer);
		std::string line;
		if(!std::getline(stream, line))
			continue;
		if(ec && stream.eof())
		{
			// last bytes without a newline: the connection is gone
			connection->shutdown();
			return JsonNode();
		}
		if(line.empty())
			continue;
		return JsonNode(line.data(), line.size(), "externalAI");
	}
}

JsonNode ExternalAI::exchange(const JsonNode & message)
{
	std::lock_guard lock(conversationMutex);
	sendMessage(message);
	return receiveMessage();
}

void ExternalAI::interrupt()
{
	connection->shutdown(); // unblock a pending read
}

// ---------------------------------------------------------------------------
// Decisions

void ExternalAI::onGameStart()
{
	connectToController();

	JsonNode hello;
	hello["type"].String() = "hello";
	hello["protocol"].Integer() = AICore::PROTOCOL_VERSION;
	hello["player"].String() = playerID.toString();
	hello["map_size"] = AICore::tileToJson(cc->getMapSize());

	// The controller answers with what it wants to decide itself
	JsonNode config = exchange(hello);
	externalBattles = config["battles"].String() == "external";
	externalDialogs = config["dialogs"].String() == "external";
	logAi->info("ExternalAI: battles %s, dialogs %s", externalBattles ? "external" : "auto", externalDialogs ? "external" : "auto");
}

JsonNode ExternalAI::chooseAction(const JsonNode & state)
{
	return exchange(state);
}

bool ExternalAI::controlsDialogs() const
{
	return externalDialogs;
}

JsonNode ExternalAI::answerQuestion(const JsonNode & question)
{
	return exchange(question);
}

bool ExternalAI::controlsBattles() const
{
	return externalBattles;
}

JsonNode ExternalAI::chooseBattleAction(const JsonNode & battle)
{
	return exchange(battle);
}

void ExternalAI::notify(const JsonNode & message)
{
	sendMessage(message);
}
