/*
 * HttpServer.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "NetworkDefines.h"

#include <boost/beast.hpp>

/// HTTP server built on Boost.Beast. Answers one request per connection
class HttpServer final : public IHttpServer
{
	using Request = boost::beast::http::request<boost::beast::http::string_body>;
	using Response = boost::beast::http::response<boost::beast::http::string_body>;

	IHttpRequestListener & listener;
	NetworkContext & context;
	std::unique_ptr<NetworkAcceptor> acceptor;

	void doAccept();
	Response handleRequest(const Request & req, boost::beast::tcp_stream & stream);

public:
	HttpServer(IHttpRequestListener & listener, NetworkContext & context);
	~HttpServer();

	void start(uint16_t port, bool localhostOnly) override;
};
