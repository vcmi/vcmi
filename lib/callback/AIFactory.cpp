/*
 * AIFactory.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "AIFactory.h"

#include "CAdventureAI.h"
#include "CGlobalAI.h"

#ifdef ENABLE_NULLKILLER2_AI
#  include "../../AI/Nullkiller2/AIGateway.h"
#endif
#ifdef ENABLE_BATTLE_AI
#  include "../../AI/BattleAI/BattleAI.h"
#endif
#ifdef ENABLE_STUPID_AI
#  include "../../AI/StupidAI/StupidAI.h"
#endif
#ifdef ENABLE_MMAI
#  include "../../AI/MMAI/MMAI.h"
#endif
#include "../../AI/EmptyAI/CEmptyAI.h"
#include "../../AI/ExternalAI/ExternalAI.h"
#include "../../AI/ModelAI/ModelAI.h"
#include "../ai/AiCatalog.h"
#include "../battle/BattleAction.h"
#include "../callback/CCallback.h"

namespace
{
/// Wraps a built-in battle AI (BattleAI, StupidAI, MMAI) so it can be picked directly as a battle-only opponent.
class BattleOnlyAIWrapper : public CAdventureAI
{
	std::string battleAIName;
	std::shared_ptr<CCallback> cb;
public:
	explicit BattleOnlyAIWrapper(std::string name)
		: battleAIName(std::move(name))
	{
	}

	std::string getBattleAIName() const override
	{
		return battleAIName;
	}

	void initGameInterface(std::shared_ptr<Environment> ENV, std::shared_ptr<CCallback> CB) override
	{
		env = ENV;
		cb = CB;
		cbc = CB;
		playerID = cb->getPlayerID().value();
	}

	void yourTurn(QuestionID questionID) override
	{
		cb->selectionMade(0, questionID);
		cb->endTurn();
	}

	void heroGotLevel(const CGHeroInstance *, PrimarySkill, const std::vector<SecondarySkill> &, bool, QuestionID questionID) override
	{
		cb->selectionMade(0, questionID);
	}

	void commanderGotLevel(const CCommanderInstance *, std::vector<ui32>, bool, QuestionID questionID) override
	{
		cb->selectionMade(0, questionID);
	}

	void showBlockingDialog(const std::string &, const std::vector<Component> &, QuestionID questionID, const int, bool, bool, bool) override
	{
		cb->selectionMade(0, questionID);
	}

	void showTeleportDialog(const CGHeroInstance *, TeleportChannelID, TTeleportExitsList, bool, QuestionID questionID) override
	{
		cb->selectionMade(0, questionID);
	}

	void showGarrisonDialog(const CArmedInstance *, const CGHeroInstance *, QuestionID questionID, const MetaString &) override
	{
		cb->selectionMade(0, questionID);
	}

	void showMapObjectSelectDialog(QuestionID questionID, const Component &, const MetaString &, const MetaString &, const std::vector<ObjectInstanceID> &) override
	{
		cb->sendQuestionAnswer(std::nullopt, questionID);
	}

	std::optional<BattleAction> makeSurrenderRetreatDecision(const BattleID &, const BattleStateInfoForRetreat &) override
	{
		return std::nullopt;
	}
};
}

std::shared_ptr<CGlobalAI> AIFactory::createAdventureAI(const std::string & name)
{
	logGlobal->info("Creating adventure AI %s", name);

	// Opponent ids (PlayerSettings::opponent, --opponent): builtin:<AI>, external:<port>, or an AI model
	if(auto id = AiRouter::OpponentId::parse(name))
	{
		if(id->isBuiltin())
			return createAdventureAI(id->model);
		if(id->isExternal())
		{
			auto ret = std::make_shared<ExternalAI>(std::stoi(id->model));
			ret->dllName = "ExternalAI";
			return ret;
		}
		auto ret = std::make_shared<ModelAI>(name);
		ret->dllName = "ModelAI";
		return ret;
	}

	if(name == "Nullkiller2")
	{
#ifdef ENABLE_NULLKILLER2_AI
		auto ret = std::make_shared<NK2AI::AIGateway>();
		ret->dllName = name;
		return ret;
#else
		throw std::runtime_error("Nullkiller2 is not available in this build!");
#endif
	}

	if(name == "ExternalAI")
	{
		auto ret = std::make_shared<ExternalAI>();
		ret->dllName = name;
		return ret;
	}

	if(isAvailableBattleAI(name))
	{
		auto ret = std::make_shared<BattleOnlyAIWrapper>(name);
		ret->dllName = name;
		return ret;
	}

	auto ret = std::make_shared<CEmptyAI>();
	ret->dllName = name;
	return ret;
}

std::shared_ptr<CBattleGameInterface> AIFactory::createBattleAI(const std::string & name)
{
	logGlobal->trace("Creating battle AI %s", name);

	if(name == "BattleAI")
#ifdef ENABLE_BATTLE_AI
		return std::make_shared<CBattleAI>();
#else
		throw std::runtime_error("BattleAI is not available in this build!");
#endif

	if(name == "StupidAI")
#ifdef ENABLE_STUPID_AI
		return std::make_shared<CStupidAI>();
#else
		throw std::runtime_error("StupidAI is not available in this build!");
#endif

	if(name == "MMAI")
#ifdef ENABLE_MMAI
		return std::make_shared<MMAI::BAI::Router>();
#else
		throw std::runtime_error("MMAI is not available in this build!");
#endif

	return std::make_shared<CEmptyAI>();
}

bool AIFactory::isAvailableBattleAI(const std::string & name)
{
#ifdef ENABLE_BATTLE_AI
	if(name == "BattleAI")
		return true;
#endif
#ifdef ENABLE_STUPID_AI
	if(name == "StupidAI")
		return true;
#endif
#ifdef ENABLE_MMAI
	if(name == "MMAI")
		return true;
#endif
	return false;
}

bool AIFactory::isAvailableAdventureAI(const std::string & name)
{
	if(auto id = AiRouter::OpponentId::parse(name))
		return id->isBuiltin() ? (isAvailableAdventureAI(id->model) || isAvailableBattleAI(id->model)) : true;
	if(name == "EmptyAI" || name == "ExternalAI")
		return true;
#ifdef ENABLE_NULLKILLER2_AI
	if(name == "Nullkiller2")
		return true;
#endif
	return isAvailableBattleAI(name);
}
