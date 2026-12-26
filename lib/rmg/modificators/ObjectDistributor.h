/*
* ObjectDistributor.h, part of VCMI engine
*
* Authors: listed in file AUTHORS in main folder
*
* License: GNU General Public License v2.0 or later
* Full text of license available in license.txt file, in main folder
*
*/

#pragma once

#include "../SeerHutTreasures.h"
#include "../Zone.h"
#include "../RmgObject.h"

class CGObjectInstance;
class ObjectTemplate;

class ObjectDistributor : public Modificator
{
	void distributeLimitedObjects();
	void distributeSeerHuts();
	void distributePrisons();

public:
	MODIFICATOR(ObjectDistributor);

	/// quest artifact budget per zone, same order as the input: required reservations first, then pool reservations, while available lasts; then the rest split evenly with today's rounding
	static std::vector<size_t> questArtifactBudgets(const std::vector<SeerHutTreasures::Reservation> & reservations, size_t available);

	void process() override;
	void init() override;
};