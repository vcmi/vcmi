# Boat

```json
{
	// Layer on which this boat moves. Possible values:
	// "land" - same rules as movement of hero on land
	// "sail" - object can move on water and interact with objects on water
	// "water" - object can walk on water but can not interact with objects
	// "air" - object can fly across any terrain but can not interact with objects or hover over unpassable terrain
	// "aviate" - object can fly across and hover over any terrain but can not interact with objects
	"layer" : "",

	// Resources required to build this boat in a shipyard
	"cost" : {
		"wood" : 10,
		"gold" : 1000
	},
	
	// If set to true, it is possible to attack wandering monsters from boat
	"onboardAssaultAllowed" : true;
	
	// If set to true, it is possible to visit object (e.g. pick up resources) from boat
	"onboardVisitAllowed" : true;
	
	// Path to file that contains animated boat movement
	"actualAnimation" : "",
	// Optional frame ranges [first, last) used for Airship movement between AVIATE and AIR layers
	"movementAnimation" : {
		"low" : [ 0, 0 ],
		"ascending" : [ 0, 0 ],
		"high" : [ 0, 0 ],
		"descending" : [ 0, 0 ],
		// Maximum upward offset of the movement and separate flag animations, in pixels
		"verticalOffset" : 0
	},
	
	// Path to file that contains animated overlay animation, such as waves around boat
	"overlayAnimation" : "",
	
	// Path to 8 files that contain animated flag of the boat. 8 files, one per each player
	"flagAnimations" : ["", "" ],
	
	// List of bonuses that will be granted to hero located in the boat
	"bonuses" : { BONUS_FORMAT }
}
```
