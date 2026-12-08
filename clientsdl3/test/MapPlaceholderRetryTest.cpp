/* CPU-only test of the production tile checksum and placeholder retry state. */
#include "Global.h"
#include <iostream>
#include "MapPlaceholderRetry.inc"

int main()
{
	using Clock=std::chrono::steady_clock;
	try
	{
		TileChecksum cached, expected;
		cached.tileX=expected.tileX=7; cached.tileY=expected.tileY=11;
		cached.checksum[0]=expected.checksum[0]=42;
		const auto start=Clock::time_point(std::chrono::seconds(1));
		cached.placeholderRetryAt=start+std::chrono::milliseconds(250);
		int retries=0;
		for(int frame=1;frame<=60;++frame)
		{
			const auto now=start+std::chrono::microseconds(frame*1000000ll/60);
			if(cached.placeholderRetryDue(now))
			{
				++retries;
				cached.placeholderRetryAt=now+std::chrono::milliseconds(250);
			}
		}
		if(retries!=4 || !(cached==expected)) throw std::runtime_error("sustained placeholder did not stay cached between four retries");
		expected.checksum[1]=1;
		if(cached==expected) throw std::runtime_error("real image change hidden by retry deadline");
		expected=cached; ++expected.tileX;
		if(cached==expected) throw std::runtime_error("scroll hidden by retry deadline");
		expected=cached; expected.placeholderRetryAt={};
		cached=expected; // Production update stores the normal new checksum before setting a placeholder deadline.
		if(cached.placeholderRetryDue(start+std::chrono::seconds(10))) throw std::runtime_error("completed image kept retrying");
		std::cout<<"Map placeholder retry: 60fps bounded retries and real changes passed\n";
	}
	catch(const std::exception & error) {std::cerr<<error.what()<<'\n';return 1;}
}
