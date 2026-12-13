/*
 * NetworkHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "NetworkHandler.h"

#include "NetworkServer.h"
#include "HttpServer.h"
#include "NetworkConnection.h"
#include "NetworkDiscovery.h"

std::unique_ptr<INetworkHandler> INetworkHandler::createHandler()
{
	return std::make_unique<NetworkHandler>();
}

NetworkHandler::NetworkHandler()
	: context(std::make_unique<NetworkContext>())
{}

std::unique_ptr<INetworkServer> NetworkHandler::createServerTCP(INetworkServerListener & listener)
{
	return std::make_unique<NetworkServer>(listener, *context);
}

std::unique_ptr<IHttpServer> NetworkHandler::createServerHTTP(IHttpRequestListener & listener)
{
	return std::make_unique<HttpServer>(listener, *context);
}

NetworkContext & NetworkHandler::getContext()
{
	return *context;
}

void NetworkHandler::post(std::function<void()> task)
{
	boost::asio::post(*context, std::move(task));
}

std::shared_ptr<INetworkConnection> NetworkHandler::createAsyncConnection(INetworkConnectionListener & listener)
{
	auto loopbackConnection = std::make_shared<InternalConnection>(listener, *context);
	loopbackConnection->connectTo(loopbackConnection);
	return loopbackConnection;
}

void NetworkHandler::connectToRemote(INetworkClientListener & listener, const std::string & host, uint16_t port)
{
	static constexpr std::chrono::seconds connectionTimeout(15);

	auto socket = std::make_shared<NetworkSocket>(*context);
	auto resolver = std::make_shared<boost::asio::ip::tcp::resolver>(*context);
	auto timer = std::make_shared<NetworkTimer>(*context, connectionTimeout);
	auto completed = std::make_shared<bool>(false);
	auto timedOut = std::make_shared<bool>(false);

	// without a timeout, connection to an unresponsive host stays pending until the OS TCP timeout, which takes minutes
	timer->async_wait([resolver, socket, completed, timedOut](const boost::system::error_code & error)
	{
		// handler of an expired timer may already be queued when the attempt completes
		if(error || *completed)
			return;

		*timedOut = true;
		boost::system::error_code ignored;
		resolver->cancel();
		socket->close(ignored);
	});

	auto finish = [timer, completed]()
	{
		*completed = true;
		timer->cancel();
	};

	auto onFailure = [&listener, finish](boost::system::error_code error)
	{
		finish();

		// operations are aborted only by the timeout above
		if(error == boost::asio::error::operation_aborted)
			error = boost::asio::error::timed_out;

		listener.onConnectionFailed(error.message());
	};

	resolver->async_resolve(host, std::to_string(port),
	[this, &listener, resolver, socket, finish, onFailure, timedOut](boost::system::error_code error, const boost::asio::ip::tcp::resolver::results_type & endpoints)
	{
		// timeout may expire after an operation succeeded, but before its handler ran
		if (!error && *timedOut)
			error = boost::asio::error::timed_out;

		if (error)
		{
			onFailure(error);
			return;
		}

		boost::asio::async_connect(*socket, endpoints, [this, socket, &listener, finish, onFailure, timedOut](boost::system::error_code error, const boost::asio::ip::tcp::endpoint& endpoint)
		{
			if (!error && *timedOut)
				error = boost::asio::error::timed_out;

			if (error)
			{
				onFailure(error);
				return;
			}
			finish();

			auto connection = std::make_shared<NetworkConnection>(listener, socket, *context);
			connection->start();

			listener.onConnectionEstablished(connection);
		});
	});
}

void NetworkHandler::run()
{
	boost::asio::executor_work_guard<decltype(context->get_executor())> work{context->get_executor()};
	context->run();
}

void NetworkHandler::createTimer(INetworkTimerListener & listener, std::chrono::milliseconds duration)
{
	auto timer = std::make_shared<NetworkTimer>(*context, duration);
	timer->async_wait([&listener, timer](const boost::system::error_code& error){
		if (!error)
			listener.onTimer();
	});
}

std::shared_ptr<IServerDiscovery> NetworkHandler::createServerDiscovery(IServerDiscoveryObserver & listener)
{
	return std::make_shared<ServerDiscovery>(*context, listener);
}

std::shared_ptr<IServerDiscoveryListener> NetworkHandler::createServerDiscoveryListener(IServerDiscoveryAnnouncer & announcer, uint16_t port)
{
	return std::make_shared<ServerDiscoveryListener>(*context, announcer, port);
}

void NetworkHandler::createInternalConnection(INetworkClientListener & listener, INetworkServer & server)
{
	auto localConnection = std::make_shared<InternalConnection>(listener, *context);

	server.receiveInternalConnection(localConnection);

	boost::asio::post(*context, [&listener, localConnection](){
		listener.onConnectionEstablished(localConnection);
	});
}

void NetworkHandler::stop()
{
	context->stop();
}
