/*
 * DamageEstimationTexts.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "IBattleInfoCallback.h"
#include "../texts/MetaString.h"

/// Status bar texts of damage and health estimates of spell previews. Battle action scripts use the damageEstimationTexts Lua module
namespace DamageEstimationTexts
{
/// Text of the base text id, or of its ".1" form for an amount of one, with "%d" replaced by the amount or range
DLL_LINKAGE MetaString plural(DamageRange amount, const std::string & baseTextID);
/// Text of the "<baseTextID>.<index>" form for the amount of health, with "%d" replaced by the amount
DLL_LINKAGE MetaString healthGain(int64_t amount, const std::string & baseTextID);
}
