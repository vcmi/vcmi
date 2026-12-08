#include "StdInc.h"
#include "client/MemoryBudgetSetup.h"
#include "lib/json/JsonNode.h"

namespace
{
constexpr uint64_t mib = 1024 * 1024;

JsonNode parse(const std::string & text)
{
	JsonParsingSettings settings;
	settings.strict = true;
	settings.mode = JsonParsingSettings::JsonFormatMode::JSON;
	return JsonNode(text.data(), text.size(), settings, "memory-calibration-test");
}

JsonNode seed()
{
	return parse(R"({"schema":1,"reason":"per-process-limit","model":"device-A","osBuild":"build-A","limitBytes":536870912})");
}

TEST(MemoryCalibration, acceptsMatchingHistoricalReportAndInclusiveBounds)
{
	auto value = seed();
	EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-A", 1024 * mib), 512 * mib);
	value["limitBytes"].Integer() = 64 * mib;
	EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-A", 1024 * mib), 64 * mib);
	value["limitBytes"].Integer() = 1024 * mib;
	EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-A", 1024 * mib), 1024 * mib);
}

TEST(MemoryCalibration, rejectsWrongHardwareOSUnknownPhysicalMemoryAndReason)
{
	auto value = seed();
	EXPECT_EQ(validatedMemoryCalibration(value, "device-B", "build-A", 1024 * mib), 0);
	EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-B", 1024 * mib), 0);
	EXPECT_EQ(validatedMemoryCalibration(value, "", "build-A", 1024 * mib), 0);
	EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "", 1024 * mib), 0);
	EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-A", 0), 0);
	value["reason"].String() = "vm-pageshortage";
	EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-A", 1024 * mib), 0);
}

TEST(MemoryCalibration, rejectsNonIntegerSchemaLimitsAndOutOfRangeValues)
{
	for(const auto & invalid : {JsonNode(-1), JsonNode(0), JsonNode(int64_t(64 * mib - 1)),
		JsonNode(int64_t(1024 * mib + 1)), JsonNode(536870912.0), JsonNode("536870912"), JsonNode(true), JsonNode{}})
	{
		auto value = seed();
		value["limitBytes"] = invalid;
		EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-A", 1024 * mib), 0);
	}
	for(const auto & invalid : {JsonNode(2), JsonNode(1.0), JsonNode("1"), JsonNode(true), JsonNode{}})
	{
		auto value = seed();
		value["schema"] = invalid;
		EXPECT_EQ(validatedMemoryCalibration(value, "device-A", "build-A", 1024 * mib), 0);
	}
	EXPECT_EQ(validatedMemoryCalibration(JsonNode{}, "device-A", "build-A", 1024 * mib), 0);
}

TEST(MemoryCalibration, strictParserRejectsDuplicatesCommentsTrailingCommasAndTrailingData)
{
	for(const auto & text : {R"({"schema":1,"schema":1})", R"({"schema":1,})",
		R"({"schema":1}// comment)", R"({"schema":1} {})", R"({'schema':1})"})
		EXPECT_EQ(parseValidatedMemoryCalibration(text, "device-A", "build-A", 1024 * mib), 0);
}

TEST(MemoryCalibration, boundedParserRejectsOverflowingNumbersBeforeJsonParsing)
{
	for(const auto & number : {"9223372036854775808", "18446744074246422528", "-9223372036854775809"})
	{
		const std::string text = R"({"schema":1,"reason":"per-process-limit","model":"device-A","osBuild":"build-A","limitBytes":)"
			+ std::string(number) + "}";
		EXPECT_EQ(parseValidatedMemoryCalibration(text, "device-A", "build-A", 1024 * mib), 0);
	}
}

TEST(MemoryCalibration, boundedParserAcceptsLimitSizeAndQuotedDigitsAndEscapes)
{
	const std::string text = R"({"schema":1,"reason":"per-process-limit","model":"device-\"123456789012345678901234567890\\","osBuild":"build-A","limitBytes":536870912})";
	const std::string model = "device-\"123456789012345678901234567890\\";
	EXPECT_EQ(parseValidatedMemoryCalibration(text, model, "build-A", 1024 * mib), 512 * mib);
	std::string padded = text + std::string(4096 - text.size(), ' ');
	EXPECT_EQ(parseValidatedMemoryCalibration(padded, model, "build-A", 1024 * mib), 512 * mib);
	padded += ' ';
	EXPECT_EQ(parseValidatedMemoryCalibration(padded, model, "build-A", 1024 * mib), 0);
	EXPECT_EQ(parseValidatedMemoryCalibration("", model, "build-A", 1024 * mib), 0);
}
}
