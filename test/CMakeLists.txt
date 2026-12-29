include(GoogleTest)
include(CheckCXXCompilerFlag)

set(googleTest_Dir ${CMAKE_CURRENT_SOURCE_DIR}/googletest)
if(EXISTS ${googleTest_Dir})
	set(GTestSrc ${googleTest_Dir}/googletest)
	set(GMockSrc ${googleTest_Dir}/googlemock)
else()
	message(FATAL_ERROR "No googletest src dir found!")
endif()

set(test_SRCS
 		StdInc.cpp
 		main.cpp
 		CMemoryBufferTest.cpp
 		CVcmiTestConfig.cpp
 		JsonComparer.cpp

 		battle/BattleHexTest.cpp
 		battle/CBattleInfoCallbackTest.cpp
 		battle/CHealthTest.cpp
		battle/CUnitStateTest.cpp
		battle/CUnitStateMagicTest.cpp
		battle/battle_UnitTest.cpp

		bonus/BonusMigrationTest.cpp
		bonus/BonusSystemTest.cpp

		battleScripts/BattleEventDescriptionTest.cpp

		entity/CArtifactTest.cpp
		entity/CCreatureTest.cpp
		entity/StackExperienceBonusesTest.cpp
		entity/StackExperienceRanksTest.cpp
		entity/CFactionTest.cpp
		entity/CHeroClassTest.cpp
		entity/CHeroTest.cpp
		entity/CSkillTest.cpp

		events/ApplyDamageTest.cpp
		events/EventBusTest.cpp

		filesystem/FilesystemTest.cpp
		filesystem/SavegamePathTest.cpp

		game/BattleSpellCastTest.cpp
		game/HeroLevelUpTest.cpp
		game/OwnerTurnBonusTest.cpp
		game/HeroPlaceholderTest.cpp
		game/HeroRecruitmentTest.cpp
		game/HeroMovementTest.cpp
		game/SpecialTerrainTest.cpp
		game/HeroSecondarySkillsTest.cpp
		game/StartingHeroTest.cpp
		game/AdventureSpellWithoutSpellbookTest.cpp
		game/ArtifactPlacementTest.cpp
		game/BlackMarketTest.cpp
		game/CreatureBankTest.cpp
		game/UniversityTest.cpp
		game/MovementCostTest.cpp
		game/SaveGameTest.cpp
		game/VictoryLossTest.cpp

		json/JsonTests.cpp

		launcher/DataMigrationTest.cpp
		../launcher/firstLaunch/datamigration.cpp

		serializer/BattleActionSerializationTest.cpp
		serializer/SaveFileTest.cpp

		map/CMapEditManagerTest.cpp
		map/CMapFormatTest.cpp
		map/CGArtifactRegressionTest.cpp
		map/HeroMissionCriticalTest.cpp
		map/HotaScriptConverterTest.cpp
		map/MapDifficultyTest.cpp
		map/MapScriptTest.cpp
		map/MapObjectDrawOrderTest.cpp
		map/VisitableFromTopTest.cpp
		map/PlayerFactionsTest.cpp
		map/ScenarioMetadataTest.cpp
		map/TinyH3MBuilderTest.cpp

		rmg/RmgObjectTest.cpp
		rmg/StandaloneObjectRulesTest.cpp

		modding/LibraryReloadTest.cpp
		modding/ModDescriptionTest.cpp
		modding/ModManagerTest.cpp
		modding/ModSnapshotTest.cpp

		quest/QuestTest.cpp
		quest/QuestAssertions.cpp
		quest/QuestScenarios.cpp
		quest/CQuestLoaderTest.cpp
		quest/CQuestSeerTest.cpp
		quest/CQuestSeerMultiTest.cpp
		quest/CQuestVisibilityTest.cpp
		quest/CQuestMarkerTest.cpp
		quest/CQuestGuardTest.cpp
		quest/CQuestBorderTest.cpp
		quest/CQuestGateTest.cpp

		rmg/CRmgTemplateTest.cpp
		rmg/CRmgTemplatePackStorageTest.cpp
		rmg/TemplatePackSelectionTest.cpp
		rmg/MonsterJoiningOptionsTest.cpp
		rmg/ObjectConfigTest.cpp
		rmg/DwellingCandidatesTest.cpp
		rmg/SeerHutTreasuresTest.cpp
		rmg/QuestArtifactPlacerTest.cpp
		rmg/ObjectDistributorTest.cpp
		rmg/ModificatorSchedulerTest.cpp
		rmg/TreasurePlacerTest.cpp
		rmg/TreasureRewardsTest.cpp

		netpacks/NetPackFixture.cpp

		spells/AbilityCasterTest.cpp
		spells/AdventureSpellEffectTest.cpp
		spells/CSpellTest.cpp
 		spells/TargetConditionTest.cpp

		spells/effects/EffectFixture.cpp
 		spells/effects/CatapultTest.cpp
 		spells/effects/CloneTest.cpp
 		spells/effects/DamageTest.cpp
 		spells/effects/DispelTest.cpp
 		spells/effects/HealTest.cpp
 		spells/effects/DemonSummonTest.cpp
		spells/effects/MoatTest.cpp
		spells/effects/ObstacleTest.cpp
		spells/effects/RemoveObstacleTest.cpp
		spells/effects/SacrificeTest.cpp
 		spells/effects/SummonTest.cpp
 		spells/effects/TeleportTest.cpp
 		spells/effects/TimedTest.cpp

 		spells/targetConditions/AbsoluteSpellConditionTest.cpp
 		spells/targetConditions/AbsoluteLevelConditionTest.cpp
 		spells/targetConditions/BonusConditionTest.cpp
 		spells/targetConditions/CreatureConditionTest.cpp
 		spells/targetConditions/ElementalConditionTest.cpp
 		spells/targetConditions/HealthValueConditionTest.cpp
 		spells/targetConditions/ImmunityNegationConditionTest.cpp
 		spells/targetConditions/NormalLevelConditionTest.cpp
 		spells/targetConditions/NormalSpellConditionTest.cpp
 		spells/targetConditions/ReceptiveFeatureConditionTest.cpp
		spells/targetConditions/ResistanceConditionTest.cpp
 		spells/targetConditions/SpellEffectConditionTest.cpp
 		spells/targetConditions/TargetConditionItemFixture.cpp

		server/lobby/ScenarioListBuilderTest.cpp
		server/battles/AcidBreathTest.cpp
		server/battles/ActionOptionsTest.cpp
		server/battles/AttackSequenceTest.cpp
		server/battles/BallistaDamageTest.cpp
		server/battles/BattleDrawTest.cpp
		server/battles/BattleTestFixture.cpp
		server/battles/BattleEventTriggerTest.cpp
		server/battles/DamageCalculatorTest.cpp
		server/battles/BindTest.cpp
		server/battles/ClonePlacementTest.cpp
		server/battles/DeathStareTest.cpp
		server/battles/DestructionTest.cpp
		server/battles/EnchantedTest.cpp
		server/battles/EnchanterTest.cpp
		server/battles/FireShieldTest.cpp
		server/battles/HotaAbilitiesTest.cpp
		server/battles/HypnotizeTest.cpp
		server/battles/UnitLimitTest.cpp
		server/battles/LifeDrainTest.cpp
		server/battles/MaxHealthChangeTest.cpp
		server/battles/WarMachineResurrectionTest.cpp
		server/battles/ResurrectionCasualtiesTest.cpp
		server/battles/MeleeActionTest.cpp
		server/battles/MoatActionTest.cpp
		server/battles/MoveActionTest.cpp
		server/battles/NoTargetActionTest.cpp
		server/battles/RangedActionTest.cpp
		server/battles/RebirthTest.cpp
		server/battles/SoulStealTest.cpp
		server/battles/SpellcastActionTest.cpp
		server/battles/SpellTargetStepTest.cpp
		server/battles/SummonGuardiansTest.cpp
		server/battles/TurnOrderTest.cpp
		server/battles/TransmutationTest.cpp
		server/activities/ActivityProcessorTest.cpp
		mapObjects/CGArtifactPickupTest.cpp
		mapObjects/CGCreatureJoiningTest.cpp
		mapObjects/PyramidTest.cpp
		mapObjects/CGCreatureSizeTest.cpp
		server/ArmyManagementTest.cpp
		server/NeutralTownEventsTest.cpp
		server/SimultaneousTurnsTest.cpp
		server/TavernRecruitmentTest.cpp
		server/TavernRumorsTest.cpp
		server/TurnStartSaveTest.cpp

		texts/TextOperationsTest.cpp

		rmg/WaterZoneLevelsTest.cpp
		rmg/GuardFallbackTest.cpp
		rmg/TownFactionFallbackTest.cpp
		rmg/ZoneFactionOrderTest.cpp
		rmg/TileDistanceIndexTest.cpp
		rmg/RmgPathTest.cpp
		rmg/RmgRoadCleanupTest.cpp
		rmg/RmgMapDumperTest.cpp
		rmg/PredictBoatTileTest.cpp
		rmg/PlayerZoneArrangementTest.cpp
		rmg/OneWayConnectionTest.cpp
		rmg/CRoadRandomizerTest.cpp
		rmg/PenroseTilingTest.cpp
		rmg/CRmgTemplatePenroseScaleTest.cpp
		rmg/GatePairingTest.cpp

		mock/BattleFake.cpp
		mock/GameHandlerTestClient.cpp
		mock/GameHandlerTestServer.cpp
		mock/mock_IGameEventCallback.cpp
 		mock/mock_MapService.cpp
 		mock/mock_MapServiceTinyH3M.cpp
 		mock/mock_BonusBearer.cpp
		mock/TinyMapGameTest.cpp
		mock/TinyH3MWriter.cpp
		mock/TinyH3MBuilder.cpp
)

set(test_HEADERS
 		StdInc.h

 		CVcmiTestConfig.h
		JsonComparer.h


 		netpacks/NetPackFixture.h

		spells/effects/EffectFixture.h

		spells/targetConditions/TargetConditionItemFixture.h

		server/battles/BattleTestFixture.h

		mock/BattleFake.h
		mock/GameHandlerTestClient.h
		mock/GameHandlerTestServer.h
		mock/mock_BonusBearer.h
		mock/mock_CStack.h
		mock/mock_IGameEventCallback.h
 		mock/mock_MapService.h
 		mock/mock_MapServiceTinyH3M.h
		mock/mock_BonusBearer.h
		mock/TownFake.h
		mock/TinyMapGameTest.h
		mock/TinyH3MWriter.h
		mock/TinyH3MBuilder.h

		quest/QuestTest.h
		quest/QuestAssertions.h
		quest/QuestScenarios.h
)

if(ENABLE_BATTLE_AI)
	file(GLOB_RECURSE BATTLE_AI_TEST_SRCS "../AI/BattleAI/*.cpp")
	list(FILTER BATTLE_AI_TEST_SRCS EXCLUDE REGEX ".*main\\.cpp$")

	list(APPEND test_SRCS
		${BATTLE_AI_TEST_SRCS}
		battleAI/BattleAISettingsTest.cpp
		battleAI/BattleEvaluatorTest.cpp
		battleAI/SpellTargetsEvaluatorTest.cpp
	)
endif()

if(ENABLE_NULLKILLER2_AI)
	list(APPEND test_SRCS
		nullkiller2/AIGatewayDialogTest.cpp
		nullkiller2/AIGatewayMovementTest.cpp
		nullkiller2/AIUtilityTest.cpp
		nullkiller2/Analyzers/ArmyManagerTest.cpp
		nullkiller2/Analyzers/BuildAnalyzerTest.cpp
		nullkiller2/Analyzers/HeroManagerTest.cpp
		nullkiller2/Analyzers/ObjectClusterizerTest.cpp
		nullkiller2/Analyzers/TileOwnersTest.cpp
		nullkiller2/Behaviors/DwellingRecruitmentTest.cpp
		nullkiller2/Behaviors/DefenceBehaviorTest.cpp
		nullkiller2/Behaviors/EscapeBehaviorTest.cpp
		nullkiller2/Behaviors/GatherArmyBehaviorTest.cpp
		nullkiller2/Behaviors/OneWayPortalBehaviorTest.cpp
		nullkiller2/Behaviors/RecruitHeroBehaviorTest.cpp
		nullkiller2/Behaviors/WaterExplorationBehaviorTest.cpp
		nullkiller2/Engine/PriorityEvaluatorTest.cpp
		nullkiller2/Engine/ResourceTradingTurnTest.cpp
		nullkiller2/Engine/TaskFailureTest.cpp
		nullkiller2/Goals/BuyArmyTest.cpp
		nullkiller2/Goals/CompleteQuestTest.cpp
		nullkiller2/Goals/CompositionTest.cpp
		nullkiller2/Goals/ExecuteHeroChainTest.cpp
		nullkiller2/Goals/ExploreNeighbourTileTest.cpp
		nullkiller2/Helpers/ExplorationHelperTest.cpp
		nullkiller2/Helpers/TinyH3MDimensionDoorExplorationTest.cpp
		nullkiller2/Pathfinding/AIPathNodePoolTest.cpp
		nullkiller2/Pathfinding/AdventureCastActionTest.cpp
		nullkiller2/Pathfinding/ArmyLossTest.cpp
		nullkiller2/Pathfinding/DimensionDoorActionTest.cpp
		nullkiller2/Pathfinding/GuardedObjectTest.cpp
		nullkiller2/Pathfinding/HiddenGuardTest.cpp
		nullkiller2/Pathfinding/SummonBoatTest.cpp
		nullkiller2/Pathfinding/DimensionDoorPathsTest.cpp
		nullkiller2/Pathfinding/TileReachTest.cpp
		nullkiller2/Pathfinding/QuestActionTest.cpp
	)

	list(APPEND test_HEADERS
		nullkiller2/Nulkiller2TestUtils.h
		nullkiller2/NullkillerTest.h
		nullkiller2/ScriptedMovementClient.h
	)
endif()

assign_source_group(${test_SRCS} ${test_HEADERS})

set(mock_HEADERS
		mock/mock_battle_IBattleState.h
		mock/mock_battle_Unit.h
		mock/mock_Creature.h
		mock/mock_CreatureService.h
		mock/mock_IBattleInfoCallback.h
		mock/mock_scripting_Pool.h
		mock/mock_spells_Mechanics.h
		mock/mock_spells_Problem.h
		mock/mock_spells_Spell.h
		mock/mock_UnitEnvironment.h
		mock/mock_UnitInfo.h
		mock/mock_vstd_RNG.h
)

if(MSVC)
	set(gtest_force_shared_crt ON CACHE BOOL "Use shared (DLL) run-time lib even when Google Test is built as static lib." FORCE)
endif()
check_cxx_compiler_flag(-Wcharacter-conversion CHARCONV)
if(CHARCONV)
	add_compile_options(-Wno-error=character-conversion) #Used in googletest
endif()
check_cxx_compiler_flag(-Wimplicit-int-float-conversion CONV)
if(CONV)
	add_compile_options(-Wno-error=implicit-int-float-conversion) #Used in googletest
endif()
check_cxx_compiler_flag(-Wdeprecated-copy-with-user-provided-copy COPY)
if(COPY)
	add_compile_options(-Wno-deprecated-copy-with-user-provided-copy) #Used in googletest
endif()
check_cxx_compiler_flag(-Wvirtual-move-assign MOVE_ASSIGN)
if(MOVE_ASSIGN)
	add_compile_options(-Wno-error=virtual-move-assign) #GCC is too strict here
endif()
add_subdirectory_with_folder("3rdparty" googletest EXCLUDE_FROM_ALL)

add_executable(vcmitest ${test_SRCS} ${test_HEADERS} ${mock_HEADERS})
# Tests link the constituent object libraries rather than the facade: that keeps
# lib globals single-instance and lets classes needed only by tests stay
# unexported, since static linking ignores visibility.
if(ENABLE_NULLKILLER2_AI)
	# Nullkiller tests use internal AI symbols, so embed its objects directly.
	target_sources(vcmitest PRIVATE $<TARGET_OBJECTS:Nullkiller2>)
endif()

set(vcmitest_LIBS gtest gmock vcmiMain vcmiservercommon ${SYSTEM_LIBS})
foreach(optional_vcmitest_target IN ITEMS vcmiLua EmptyAI StupidAI MMAI TBB::tbb)
	if(TARGET ${optional_vcmitest_target})
		list(APPEND vcmitest_LIBS ${optional_vcmitest_target})
	endif()
endforeach()
target_link_libraries(vcmitest PRIVATE ${vcmitest_LIBS})

target_include_directories(vcmitest
		PUBLIC	${CMAKE_CURRENT_SOURCE_DIR}
		PRIVATE	${GTestSrc}
		PRIVATE	${GTestSrc}/include
		PRIVATE	${GMockSrc}
		PRIVATE	${GMockSrc}/include
)

# Running tests one by one using ctest not recommended due to vcmi having
# slow global initialization.
gtest_discover_tests(vcmitest
	WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/bin/")

vcmi_set_output_dir(vcmitest "")

enable_pch(vcmitest)

file (GLOB_RECURSE testdata "testdata/*.*")
foreach(resource ${testdata})
	get_filename_component(filename ${resource} NAME)
	get_filename_component(dir ${resource} DIRECTORY)
	get_filename_component(dirname ${dir} NAME)
	set (output "")
	while(NOT ${dirname} STREQUAL testdata)
		get_filename_component(path_component ${dir} NAME)
		set (output "${path_component}/${output}")
		get_filename_component(dir ${dir} DIRECTORY)
		get_filename_component(dirname ${dir} NAME)
	endwhile()
	set(output "${CMAKE_BINARY_DIR}/bin/test/testdata/${output}/${filename}")
	configure_file(${resource} ${output} COPYONLY)
endforeach()
