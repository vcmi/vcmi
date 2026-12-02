/*
 * HttpCommon.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "HttpCommon.h"

#ifdef ENABLE_LIBCURL

#include "../../Version.h"

#ifdef VCMI_ANDROID
#include "../CAndroidVMHelper.h"
#endif

#include <curl/curl.h>

namespace
{
template<typename T>
void setOption(CURL * handle, CURLoption option, T value)
{
	CURLcode result = curl_easy_setopt(handle, option, value);
	if(result != CURLE_OK)
		throw std::runtime_error("Failed to set libcurl option " + std::to_string(option) + ": " + curl_easy_strerror(result));
}
}

HttpCurlSetup::HttpCurlSetup(const std::string & proxy, bool ignoreSslErrors)
	: proxy(proxy)
	, ignoreSslErrors(ignoreSslErrors)
{
	CURLcode initResult = curl_global_init(CURL_GLOBAL_DEFAULT);
	if(initResult != CURLE_OK)
		throw std::runtime_error(std::string("Failed to initialize libcurl: ") + curl_easy_strerror(initResult));

#if defined(VCMI_ANDROID)
	// OpenSSL can't read Android certificate store, so it is provided by Java code
	CAndroidVMHelper envHelper;
	caCertificates = envHelper.callStaticStringMethod(CAndroidVMHelper::NATIVE_METHODS_DEFAULT_CLASS, "getSystemCACertificates");
#elif defined(VCMI_XDG)
	// CA bundle path built into libcurl belongs to the build machine, which may differ from the system we run on (e.g. in AppImage)
	static const std::array<const char *, 5> caBundleLocations = {
		"/etc/ssl/certs/ca-certificates.crt", // Debian, Ubuntu, Arch, Gentoo
		"/etc/pki/tls/certs/ca-bundle.crt", // Fedora, RHEL
		"/etc/ssl/ca-bundle.pem", // openSUSE
		"/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", // CentOS
		"/etc/ssl/cert.pem", // Alpine, BSD
	};

	for(const auto * location : caBundleLocations)
	{
		if(boost::filesystem::exists(location))
		{
			caCertificatesPath = location;
			break;
		}
	}

	if(caCertificatesPath.empty())
		logNetwork->warn("CA certificates bundle not found, using libcurl defaults");
#endif
}

HttpCurlSetup::~HttpCurlSetup()
{
	curl_global_cleanup();
}

void HttpCurlSetup::apply(void * curlHandle) const
{
	CURL * handle = static_cast<CURL *>(curlHandle);
	const std::string userAgent = std::string("VCMI/") + GameConstants::VCMI_VERSION;

	setOption(handle, CURLOPT_USERAGENT, userAgent.c_str());
	setOption(handle, CURLOPT_NOSIGNAL, 1L);
	setOption(handle, CURLOPT_FOLLOWLOCATION, 1L);
	setOption(handle, CURLOPT_MAXREDIRS, 10L);
	// redirects may only lead to encrypted connections
#if LIBCURL_VERSION_NUM >= 0x075500
	setOption(handle, CURLOPT_PROTOCOLS_STR, "http,https");
	setOption(handle, CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
	setOption(handle, CURLOPT_PROTOCOLS, static_cast<long>(CURLPROTO_HTTP | CURLPROTO_HTTPS));
	setOption(handle, CURLOPT_REDIR_PROTOCOLS, static_cast<long>(CURLPROTO_HTTPS));
#endif
	// TLS 1.2 is disabled by default on Windows 7 and must be requested explicitly
	setOption(handle, CURLOPT_SSLVERSION, static_cast<long>(CURL_SSLVERSION_TLSv1_2));
	// revocation servers are often unreachable behind firewalls, which would make Schannel reject the connection
	setOption(handle, CURLOPT_SSL_OPTIONS, static_cast<long>(CURLSSLOPT_REVOKE_BEST_EFFORT));

	if(!proxy.empty())
		setOption(handle, CURLOPT_PROXY, proxy.c_str());

	if(ignoreSslErrors)
	{
		setOption(handle, CURLOPT_SSL_VERIFYPEER, 0L);
		setOption(handle, CURLOPT_SSL_VERIFYHOST, 0L);
	}

	if(!caCertificates.empty())
	{
		curl_blob blob = {const_cast<char *>(caCertificates.data()), caCertificates.size(), CURL_BLOB_COPY};
		setOption(handle, CURLOPT_CAINFO_BLOB, &blob);
	}

	if(!caCertificatesPath.empty())
		setOption(handle, CURLOPT_CAINFO, caCertificatesPath.c_str());
}

#endif
