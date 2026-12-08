#include "StdInc.h"
#include "MemoryBudgetSetup.h"
#include "../lib/memory/MemoryBudget.h"
#include "../lib/VCMIDirs.h"
#include "../lib/json/JsonNode.h"
#include <fstream>
#ifdef VCMI_IOS
#include <sys/sysctl.h>
#endif

uint64_t validatedMemoryCalibration(const JsonNode & data, const std::string & model,
	const std::string & osBuild, uint64_t physicalMemory)
{
	if (!data.isStruct() || data["schema"].getType() != JsonNode::JsonType::DATA_INTEGER
		|| !data["reason"].isString() || !data["model"].isString() || !data["osBuild"].isString()
		|| data["limitBytes"].getType() != JsonNode::JsonType::DATA_INTEGER
		|| data["schema"].Integer() != 1 || data["reason"].String() != "per-process-limit"
		|| model.empty() || osBuild.empty() || data["model"].String() != model
		|| data["osBuild"].String() != osBuild || !data["limitBytes"].isNumber())
		return 0;
	const auto value = data["limitBytes"].Integer();
	// Physical memory is only a sanity bound for an imported report, not the
	// formula for an app's process cap.
	if (value < 64 * 1024 * 1024 || !physicalMemory || static_cast<uint64_t>(value) > physicalMemory)
		return 0;
	return static_cast<uint64_t>(value);
}

uint64_t parseValidatedMemoryCalibration(std::string_view text, const std::string & model,
	const std::string & osBuild, uint64_t physicalMemory)
{
	if(text.empty() || text.size() > 4096)
		return 0;
	// This fixed schema needs no 19-digit numbers. Bound tokens before the JSON parser's integer accumulator.
	bool quoted = false, escaped = false;
	size_t digits = 0;
	for(char character : text)
	{
		if(quoted)
		{
			if(escaped)
				escaped = false;
			else if(character == '\\')
				escaped = true;
			else if(character == '"')
				quoted = false;
			continue;
		}
		if(character == '"')
			quoted = true;
		if(character >= '0' && character <= '9')
		{
			if(++digits > 18)
				return 0;
		}
		else
			digits = 0;
	}
	try
	{
		JsonParsingSettings parsing;
		parsing.strict = true;
		parsing.mode = JsonParsingSettings::JsonFormatMode::JSON;
		return validatedMemoryCalibration(JsonNode(text.data(), text.size(), parsing, "memory-limit.json"),
			model, osBuild, physicalMemory);
	}
	catch(const std::exception &)
	{
		return 0;
	}
}

void configureProcessMemoryBudget()
{
#ifdef VCMI_IOS
	const auto stringSysctl = [](const char * name) {
		std::array<char, 128> value{};
		size_t length = value.size();
		if (sysctlbyname(name, value.data(), &length, nullptr, 0) || !length || length > value.size())
			return std::string{};
		return std::string(value.data(), strnlen(value.data(), length));
	};
	uint64_t physical = 0;
	size_t length = sizeof(physical);
	if (sysctlbyname("hw.memsize", &physical, &length, nullptr, 0) || length != sizeof(physical))
		physical = 0;
	const auto path = VCMIDirs::get().userConfigPath() / "memory-limit.json";
	std::ifstream input(path.string(), std::ios::binary);
	std::array<char, 4097> bytes{};
	input.read(bytes.data(), bytes.size());
	const auto count = input.gcount();
	uint64_t calibration = 0;
	if (!input.bad() && count > 0 && count <= 4096)
		calibration = parseValidatedMemoryCalibration(std::string_view(bytes.data(), static_cast<size_t>(count)),
			stringSysctl("hw.machine"), stringSysctl("kern.osversion"), physical);
	if(!calibration)
		logGlobal->warn("Memory calibration is missing, invalid, oversized or mismatched; historical device limit is unknown.");
	MemoryBudget::instance().configureCalibratedLimit(calibration);
	const auto observation = MemoryBudget::instance().observe();
	const char * source = observation.sample.headroom.source == MemorySource::DeviceCalibration ? "device-calibration"
		: observation.sample.headroom.source == MemorySource::IOSProcessAvailableMemory ? "system-headroom" : "unknown";
	logGlobal->info("Memory budget source=%s historicalCalibrationBytes=%llu reserveBytes=%llu", source,
		static_cast<unsigned long long>(observation.calibratedLimitBytes),
		static_cast<unsigned long long>(observation.reserveBytes));
#endif
}
