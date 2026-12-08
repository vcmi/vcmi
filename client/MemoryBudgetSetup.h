#pragma once

#include <cstdint>
#include <string>
#include <string_view>

class JsonNode;

// A historical device report is a calibration, never a live OS limit.
uint64_t validatedMemoryCalibration(const JsonNode & data, const std::string & model,
	const std::string & osBuild, uint64_t physicalMemory);
// Bounded strict JSON; unquoted digit runs longer than 18 are outside this schema.
uint64_t parseValidatedMemoryCalibration(std::string_view text, const std::string & model,
	const std::string & osBuild, uint64_t physicalMemory);
void configureProcessMemoryBudget();
