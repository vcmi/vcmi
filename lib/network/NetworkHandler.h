/*
 * NetworkHandler.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "NetworkDefines.h"

class NetworkHandler final : public INetworkHandler
{
	std::unique_ptr<NetworkContext> context;

public:
	NetworkHandler();

	std::unique_ptr<INetworkServer> createServerTCP(INetworkServerListener & listener) override;
	std::unique_ptr<IHttpServer> createServerHTTP(IHttpRequestListener & listener) override;
	void connectToRemote(INetworkClientListener & listener, const std::string & host, uint16_t port) override;
	void createInternalConnection(INetworkClientListener & listener, INetworkServer & server) override;
	std::shared_ptr<INetworkConnection> createAsyncConnection(INetworkConnectionListener & listener) override;
	void createTimer(INetworkTimerListener & listener, std::chrono::milliseconds duration) override;
	void post(std::function<void()> task) override;
	std::shared_ptr<IServerDiscovery> createServerDiscovery(IServerDiscoveryObserver & listener) override;
	std::shared_ptr<IServerDiscoveryListener> createServerDiscoveryListener(IServerDiscoveryAnnouncer & announcer, uint16_t port = 3030) override;

	void run() override;
	void stop() override;

	NetworkContext & getContext();
};
