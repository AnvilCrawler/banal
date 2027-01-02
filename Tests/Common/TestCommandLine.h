#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Banal::Testing
{

	enum class TestBinary : uint8_t
	{
		Engine = 0,
		Editor
	};

	enum class GoldenMode : uint8_t
	{
		Strict = 0,
		Loose
	};

	// The engine's own flags of a test executable. Paths are UTF-8.
	struct TestOptions
	{
		int32_t GpuIndex = -1; // -1 selects a device automatically
		GoldenMode Goldens = GoldenMode::Strict;
		std::string UpdateGoldensDirectory;
		std::string DeathTest;
		std::string RpcCoverageReport;
		bool ListGpus = false;
	};

	// Moves the engine's flags out of arguments and into outOptions, leaving the rest for doctest.
	// A flag's value may follow it or be joined with '='. Returns false and sets outError on a bad command line.
	bool ParseTestCommandLine(TestBinary binary, std::vector<std::string>& arguments, TestOptions& outOptions, std::string& outError);

}
