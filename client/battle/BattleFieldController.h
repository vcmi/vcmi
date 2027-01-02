/*
 * BattleFieldController.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../../lib/battle/BattleHexArray.h"
#include "../../lib/battle/actions/ActionOption.h"
#include "../../lib/Point.h"
#include "../gui/CIntObject.h"
#include "../widgets/ControllerPrompt.h"

class CStack;
class Rect;

namespace hd2d
{
struct BattleGatherer;
struct BattleScene;
}

class BattleHero;
class CAnimation;
class Canvas;
class IImage;
class BattleInterface;

/// Handles battlefield grid as well as rendering of background layer of battle interface
class BattleFieldController : public CIntObject
{
	friend struct hd2d::BattleGatherer;

	BattleInterface & owner;

	/// 3D battle scene, fills the screen independently of the size of this widget
	std::shared_ptr<hd2d::BattleScene> scene;
	bool sceneDrawn = false; ///< the scene is already drawn since the last update
	bool cameraMoved = false; ///< the current gesture has turned the camera

	/// Cursor test and cursor position on the field, in the coordinates of the 2D battlefield at pos, also in 3D
	bool isOverField(const Point & cursor) const;
	Point onField(const Point & cursor, bool bodies = true) const;
	/// Moves the cursor to a point of the field
	void aimAt(const Point & onField);
	void showAboveScene(Canvas & canvas);

	ControllerPrompt::Renderer promptRenderer;
	void showControllerPrompts(Canvas & canvas);
	bool nativeController = true;
	bool controllerFocusInitialized = false;
	std::array<double, 2> navigationAxis{};
	uint32_t navigationRepeat = 0;
	std::array<double, 2> unitNavigationAxis{};
	uint32_t unitNavigationRepeat = 0;
	const CStack * controllerActor = nullptr;
	int attackDirectionStep = 0;
	uint32_t attackDirectionRepeat = 0;
	BattleHex attackDirectionTarget;

	bool usesNativeController() const;
	bool allowsControllerPrimaryAction() const;
	void resetControllerPress();
	void controllerInputCanceled() override;
	void focusHex(BattleHex hex);
	void moveControllerFocus();
	void moveControllerUnitFocus();
	bool hasControllerAttackDirections() const;
	bool cycleControllerAttackDirection(int step);
	bool controllerAxisMoved(EShortcut axis, double value) override;
	bool translateControllerShortcuts(std::vector<EShortcut> & shortcuts) const override;
	void keyPressed(EShortcut key) override;
	void keyReleased(EShortcut key) override;
	void keyCanceled(EShortcut key) override;
	void inputModeChanged(InputMode mode) override;
	void clickReleased(const Point & cursorPosition) override;
	void activateHoveredHex();

	std::shared_ptr<IImage> background;
	std::shared_ptr<IImage> cellBorder;
	std::shared_ptr<IImage> cellUnitMovementHighlight;
	std::shared_ptr<IImage> cellUnitMaxMovementHighlight;
	std::shared_ptr<IImage> cellShade;
	std::shared_ptr<CAnimation> rangedFullDamageLimitImages;
	std::shared_ptr<CAnimation> shootingRangeLimitImages;

	/// Canvas that contains background, hex grid (if enabled), absolute obstacles and movement range of active stack
	std::unique_ptr<Canvas> backgroundWithHexes;

	/// Whether backgroundWithHexes was built as a GPU render target; compared against usesGpuLayer()
	/// on each rebuild since a colour-scheme change can flip GPU rendering mid-battle
	bool backgroundOnGpu = false;

	/// Value of IScreenHandler::offscreenCanvasGeneration() backgroundWithHexes was created under
	uint32_t backgroundGeneration = 0;

	/// True if backgroundWithHexes does not exist, was built for another GPU/software mode, or lost its contents
	bool isBackgroundCanvasStale() const;

	/// Allocates backgroundWithHexes on first use, or recreates it if it is stale.
	/// Deferred out of the constructor, which runs on the network thread where creating a render
	/// target would steal the GL context
	void ensureBackgroundCanvas();

	/// True while the battlefield draws into the GPU layer rather than the screen surface
	bool usesGpuLayer() const;

	/// Set when the background is stale; the rebuild itself must happen at paint time
	bool backgroundNeedsRebuild = true;

	void rebuildBackgroundWithHexes();

	/// Hexes the active stack can move to or attack
	BattleHexArray getShadedHexes();

	/// direction which will be used to perform attack with current cursor position
	Point currentAttackOriginPoint;

	/// hex currently under mouse hover
	BattleHex hoveredHex;

	/// hexes to which the currently active stack can move (for double-wide units only the head is considered)
	BattleHexArray availableHexes;

	/// hexes that when in front of a unit cause it's amount box to move back
	std::array<bool, GameConstants::BFIELD_SIZE> stackCountOutsideHexes;

	void showHighlightedHex(Canvas & to, std::shared_ptr<IImage> highlight, const BattleHex & hex, bool darkBorder);

	BattleHexArray getMovementRangeForHoveredStack();
	BattleHexArray getHighlightedHexesForMovementTarget();

	/// Mask of the directions that the approaches use
	static std::array<bool, 8> approachDirections(const std::vector<ActionApproach> & approaches);
	/// Cursor test point of each allowed direction around the hex, invalid for the others
	std::array<Point, 8> directionPoints(const BattleHex & myNumber, const std::array<bool, 8> & allowedDirections) const;
	/// Returns the allowed direction of attack on the hex nearest to the cursor, or NONE if no direction is allowed
	BattleHex::EDir selectNearestDirection(const BattleHex & myNumber, const std::array<bool, 8> & allowedDirections) const;

	// Range limit highlight helpers

	/// get all hexes within a certain distance of given hex
	BattleHexArray getRangeHexes(const BattleHex & sourceHex, uint8_t distance) const;

	/// get only hexes at the limit of a range
	BattleHexArray getRangeLimitHexes(const BattleHex & hoveredHex, const BattleHexArray & hexRange, uint8_t distanceToLimit) const;

	/// calculate if a hex is in range limit and return its index in range
	bool isHexInRangeLimit(const BattleHex & hex, const BattleHexArray & rangeLimitHexes, int * hexIndexInRangeLimit) const;

	/// get an array that has for each hex in range, an array with all directions where an outside neighbour hex exists
	std::vector<std::vector<BattleHex::EDir>> getOutsideNeighbourDirectionsForLimitHexes(const BattleHexArray & rangeHexes, const BattleHexArray & rangeLimitHexes) const;

	/// Frame of the range limit images for a hex with outside neighbours in these directions
	static size_t rangeLimitFrame(const std::vector<BattleHex::EDir> & directions);

	/// calculates what image to use as range limit, depending on the direction of neighbours
	/// a mask is used internally to mark the directions of all neighbours
	/// based on this mask the corresponding image is selected
	std::vector<std::shared_ptr<IImage>> calculateRangeLimitHighlightImages(std::vector<std::vector<BattleHex::EDir>> hexesNeighbourDirections, std::shared_ptr<CAnimation> limitImages);

	/// calculates all hexes for a range limit and what images to be shown as highlight for each of the hexes
	void calculateRangeLimitAndHighlightImages(const BattleHex & sourceHex, uint8_t distance, std::shared_ptr<CAnimation> rangeLimitImages, BattleHexArray & rangeLimitHexes, std::vector<std::shared_ptr<IImage>> & rangeLimitHexesHighlights);

	void showBackground(Canvas & canvas);
	void showBackgroundImage(Canvas & canvas);
	void showBackgroundImageWithHexes(Canvas & canvas);
	void showHighlightedHexes(Canvas & canvas);
	void updateAccessibleHexes();

	BattleHex getHexAtPosition(Point hoverPosition);

	/// Checks whether selected pixel is transparent, uses local coordinates of a hex
	bool isPixelInHex(Point const & position);
	size_t selectBattleCursor(const BattleHex & myNumber);

	void gesture(bool on, const Point & initialPosition, const Point & finalPosition) override;
	void gesturePanning(const Point & initialPosition, const Point & currentPosition, const Point & lastUpdateDistance) override;
	void gesturePinch(const Point & centerPosition, double lastUpdateFactor) override;
	void wheelScrolled(int distance) override;
	void mouseMoved(const Point & cursorPosition, const Point & lastUpdateDistance) override;
	void clickPressed(const Point & cursorPosition) override;
	void showPopupWindow(const Point & cursorPosition) override;
	void activate() override;
	void deactivate() override;

	void showAll(Canvas & to) override;
	void show(Canvas & to) override;
	void tick(uint32_t msPassed) override;

	bool receiveEvent(const Point & position, int eventType) const override;

public:
	void activeStackChanged();
	BattleFieldController(BattleInterface & owner);

	void createHeroes();

	void redrawBackgroundWithHexes();
	void renderBattlefield(Canvas & canvas);

	/// Returns position of hex relative to owner (BattleInterface)
	Rect hexPositionLocal(const BattleHex & hex) const;

	/// Returns position of hex relative to game window
	Rect hexPositionAbsolute(const BattleHex & hex) const;

	/// Returns ID of currently hovered hex or BattleHex::INVALID if none
	BattleHex getHoveredHex();

	/// Returns the currently hovered stack
	const CStack* getHoveredStack();

	/// Returns the stack hovered in the battle queue, or nullptr if none is hovered there
	const CStack* getQueueHoveredStack() const;

	/// returns true if stack should render its stack count image in default position - outside own hex
	bool stackCountOutsideHex(const BattleHex & number) const;

	/// Returns the approach of the non-empty list with the direction nearest to the cursor
	ActionApproach selectApproach(const BattleHex & hex, const std::vector<ActionApproach> & approaches) const;

	/// starts screen shake effect (used by earthquake spell)
	void startShakeAnimation();

private:
	void updateShake();

	/// current shake offset and animation progress
	Point shakeOffset;
	int shakeFrameCounter = 0;
	int shakeFrameTotal = 0;
};
