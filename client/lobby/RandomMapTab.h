/*
 * RandomMapTab.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "CSelectionBase.h"

#include "../../lib/FunctionList.h"
#include "../../lib/GameConstants.h"
#include "../../lib/rmg/CRmgTemplate.h"
#include "../gui/InterfaceObjectConfigurable.h"

#include <optional>

class CMapGenOptions;
class CRmgTemplatePack;

class CToggleButton;
class CLabel;
class CLabelGroup;
class CSlider;
class CPicture;
class CTextInput;
class TransparentFilledRectangle;

class RandomMapTab : public InterfaceObjectConfigurable
{
public:
	RandomMapTab();

	void updateMapInfoByHost();
	void setMapGenOptions(std::shared_ptr<CMapGenOptions> opts);
	void setTemplatePack(const CRmgTemplatePack *);

	void saveOptions(const CMapGenOptions & options);
	void loadOptions();
	CMapGenOptions & obtainMapGenOptions() {return *mapGenOptions;}
	bool isCustomMapSizeMode() const { return customMapSizeMode; }
	size_t getCustomMapSizeIconFrame() const;

	CFunctionList<void(std::shared_ptr<CMapGenOptions>)> mapGenOptionsChanged;

private:
	void deactivateButtonsFrom(CToggleGroup & group, const std::set<int> & allowed);
	std::vector<int> getStandardMapSizes() const;
	std::optional<int> getMapSizeForButtonId(int btnId) const;
	bool isCustomSizeButtonId(int btnId) const;
	void onToggleMapSize(int btnId);
	void extendRoadButtonHitAreas();
	void openTemplateSelection();

	std::shared_ptr<CMapGenOptions> mapGenOptions;
	
	//options allowed - need to store as impact each other
	std::set<int> playerCountAllowed;
	std::set<int> playerTeamsAllowed;
	std::set<int> compCountAllowed;
	std::set<int> compTeamsAllowed;
	bool customMapSizeMode = false;

};

class TeamAlignmentsWidget: public InterfaceObjectConfigurable
{
public:
	TeamAlignmentsWidget(RandomMapTab & randomMapTab);
	
private:
	void checkTeamCount();

	std::shared_ptr<CFilledTexture> background;
	std::shared_ptr<CLabelGroup> labels;
	std::shared_ptr<CButton> buttonOk;
	std::shared_ptr<CButton> buttonCancel;
	std::vector<std::shared_ptr<CToggleGroup>> players;
	std::vector<std::shared_ptr<CIntObject>> placeholders;
};

class TeamAlignments: public CWindowObject
{
	std::shared_ptr<TeamAlignmentsWidget> widget;
public:
	TeamAlignments(RandomMapTab & randomMapTab);
};

class RandomMapTab;

class SetSizeWindow: public CWindowObject
{
	std::shared_ptr<FilledTexturePlayerColored> backgroundTexture;
	std::vector<std::shared_ptr<CLabel>> titles;
	std::shared_ptr<CButton> buttonOk;
	std::shared_ptr<CButton> buttonCancel;
	std::shared_ptr<CButton> buttonMapLayers;
	std::vector<std::shared_ptr<CLabel>> sizeLabels;

	std::vector<std::shared_ptr<CTextInput>> numInputs;
	std::vector<std::shared_ptr<TransparentFilledRectangle>> rectangles;
	/// Layers chosen for new level count, applied only together with it
	std::vector<MapLayerId> mapLayers;
public:
	SetSizeWindow(RandomMapTab & randomMapTab, int3 initSize, const std::function<void(int3)> & cb);
};

class MapLayerSelection : public CWindowObject
{
	std::shared_ptr<CButton> buttonOk;
	std::shared_ptr<CButton> buttonCancel;
	std::shared_ptr<FilledTexturePlayerColored> backgroundTexture;
	std::vector<std::shared_ptr<CLabel>> titles;
	std::vector<std::shared_ptr<CLabel>> levelLabels;
	std::vector<std::shared_ptr<CLabel>> layerLabels;
	std::vector<std::shared_ptr<CButton>> prevButtons;
	std::vector<std::shared_ptr<CButton>> nextButtons;
	std::vector<MapLayerId> selectedLayers;
public:
	MapLayerSelection(std::vector<MapLayerId> & mapLayers, int initialLevels);
};
