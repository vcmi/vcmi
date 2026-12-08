cmake_minimum_required(VERSION 3.20)
project(VCMIMemoryBudgetTest LANGUAGES CXX)

set(VCMI_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")
find_package(Boost CONFIG REQUIRED)
find_package(TBB CONFIG REQUIRED)
add_subdirectory("${VCMI_ROOT}/test/googletest" googletest)
add_library(vcmi-memory-core STATIC "${VCMI_ROOT}/lib/memory/MemoryBudget.cpp")
target_sources(vcmi-memory-core PRIVATE
	"${VCMI_ROOT}/client/MemoryBudgetSetup.cpp"
	"${VCMI_ROOT}/lib/json/JsonNode.cpp"
	"${VCMI_ROOT}/lib/json/JsonParser.cpp"
	"${VCMI_ROOT}/lib/json/JsonFormatException.cpp"
	"${VCMI_ROOT}/lib/texts/TextOperations.cpp"
	"${VCMI_ROOT}/lib/logging/CLogger.cpp"
	"${VCMI_ROOT}/lib/CThreadHelper.cpp"
	"${VCMI_ROOT}/lib/vstd/DateUtils.cpp")
target_compile_features(vcmi-memory-core PUBLIC cxx_std_20)
target_include_directories(vcmi-memory-core PRIVATE "${VCMI_ROOT}/lib" "${VCMI_ROOT}/include" ${Boost_INCLUDE_DIRS})
add_executable(vcmi-memory-budget-test MemoryBudgetTest.cpp MemoryCalibrationTest.cpp)
target_include_directories(vcmi-memory-budget-test PRIVATE "${VCMI_ROOT}" "${VCMI_ROOT}/include" "${VCMI_ROOT}/test" ${Boost_INCLUDE_DIRS})
target_link_libraries(vcmi-memory-budget-test PRIVATE vcmi-memory-core GTest::gmock GTest::gtest_main TBB::tbb)
if(APPLE)
	target_compile_options(vcmi-memory-core PRIVATE -ffunction-sections -fdata-sections)
	target_link_options(vcmi-memory-budget-test PRIVATE -Wl,-dead_strip)
endif()
enable_testing()
add_test(NAME MemoryBudget COMMAND vcmi-memory-budget-test)
set_tests_properties(MemoryBudget PROPERTIES ENVIRONMENT "UBSAN_OPTIONS=halt_on_error=1;ASAN_OPTIONS=halt_on_error=1")
