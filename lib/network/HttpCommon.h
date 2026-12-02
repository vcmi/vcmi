/*
 * HttpCommon.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#ifdef ENABLE_LIBCURL

/// libcurl setup shared by HttpDownloader and HttpClient: user agent, allowed protocols, TLS version,
/// proxy and the system's CA certificates (found where libcurl cannot find them itself).
/// Internal to lib/network; `handle` is a CURL *.
class HttpCurlSetup : boost::noncopyable
{
	std::string proxy;
	std::string caCertificates; ///< PEM certificates provided by the system, on platforms where libcurl cannot find them
	std::string caCertificatesPath; ///< CA bundle file of the system, on platforms where libcurl cannot find it
	bool ignoreSslErrors;

public:
	/// proxy: proxy URL in libcurl format, e.g. "socks5h://host:port". If empty, proxy environment variables are used
	/// Calls curl_global_init; throws if libcurl cannot be initialised
	HttpCurlSetup(const std::string & proxy, bool ignoreSslErrors);
	~HttpCurlSetup();

	/// Applies every shared option to an easy handle; throws std::runtime_error if libcurl rejects one
	void apply(void * handle) const;
};

#endif
