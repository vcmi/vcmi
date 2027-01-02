/*
 * BattleEffectsController.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/battle/BattleHex.h"
#include "../../lib/Point.h"
#include "../../lib/Color.h"
#include "../../lib/filesystem/ResourcePath.h"
#include "BattleConstants.h"

namespace hd2d { struct BattleGatherer; }

class BattleAction;
struct BattleTriggerEffect;
struct BattleAnimationPlayed;

class CAnimation;
class Canvas;
class BattleInterface;
class BattleRenderer;
class EffectAnimation;

struct ColorMuxerEffect
{
	std::vector<ColorRGBA> effectColors;
	std::vector<float> transparency;
	std::vector<float> timePoints;
};

/// Struct for battle effect animation e.g. morale, prayer, armageddon, bless,...
struct BattleEffect
{
	enum class AnimType : ui8 
	{
		DEFAULT = 0, //If we have such animation
		REVERSE = 1 //Reverse DEFAULT will be used
	};

	AnimType type;
	Point pos; //position on the screen
	float currentFrame = 0.0;
	float transparencyFactor = 1.0;
	std::shared_ptr<CAnimation> animation;
	int effectID; //uniqueID equal ot ID of appropriate CSpellEffectAnim
	BattleHex tile; //Indicates if effect which hex the effect is drawn on
};

/// Controls rendering of effects in battle, e.g. from spells, abilities and various other actions like morale
class BattleEffectsController
{
	friend struct hd2d::BattleGatherer;

	BattleInterface & owner;

	/// list of current effects that are being displayed on screen (spells & creature abilities)
	std::vector<BattleEffect> battleEffects;

	std::map<std::string, ColorMuxerEffect> colorMuxerEffects;

	void loadColorMuxers();
public:
	const ColorMuxerEffect &getMuxerEffect(const std::string & name);

	BattleEffectsController(BattleInterface & owner);

	void startAction(const BattleAction & action);

	//displays custom effect on the battlefield
	void displayEffect(EBattleEffect effect, const BattleHex & destTile);
	void displayEffect(EBattleEffect effect, const AudioPath & soundFile, const BattleHex & destTile, float transparencyFactor = 1.f);
	void displayAnimation(const AnimationPath & animation, const AudioPath & soundFile, const BattleHexArray & destTiles, float transparencyFactor = 1.f);

	void battleTriggerEffect(const BattleTriggerEffect & bte);
	void battleAnimationPlayed(const BattleAnimationPlayed & pack);

	void collectRenderableObjects(BattleRenderer & renderer);

	friend class EffectAnimation;
};
