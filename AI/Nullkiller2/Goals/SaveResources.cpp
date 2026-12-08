/*
* SaveResources.cpp, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/
#include "StdInc.h"
#include "SaveResources.h"
#include "../AIGateway.h"
#include "../Behaviors/CaptureObjectsBehavior.h"

namespace NK2AI
{

using namespace Goals;

bool SaveResources::operator==(const SaveResources & other) const
{
	return reserveForBoat == other.reserveForBoat;
}

void SaveResources::accept(AIGateway * aiGw)
{
	if(reserveForBoat)
		aiGw->nullkiller->reserveBoatResources(resources);
	else
		aiGw->nullkiller->lockResources(resources);

	logAi->debug("Locked resources %s", resources.toString());
	throw goalFulfilledException(sptr(*this));
}

std::string SaveResources::toString() const
{
	return "SaveResources " + resources.toString();
}

}
