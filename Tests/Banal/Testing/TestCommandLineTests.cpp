#include "Common/TestCommandLine.h"

#include <doctest.h>

using namespace Banal::Testing;

TEST_SUITE("Unit")
{
	TEST_CASE("Testing: engine flags are removed and doctest flags are kept")
	{
		std::vector<std::string> arguments = { "--gpu", "1", "-tc=Build: *", "--golden-mode=loose", "--list-gpus", "--update-goldens",
			"out" };
		TestOptions options;
		std::string error;

		REQUIRE(ParseTestCommandLine(TestBinary::Engine, arguments, options, error));
		CHECK(arguments == std::vector<std::string>{ "-tc=Build: *" });
		CHECK(options.GpuIndex == 1);
		CHECK(options.Goldens == GoldenMode::Loose);
		CHECK(options.ListGpus);
		CHECK(options.UpdateGoldensDirectory == "out");
	}

	TEST_CASE("Testing: bad engine flag values are rejected")
	{
		const std::vector<std::vector<std::string>> badCommandLines = {
			{ "--gpu" },
            { "--gpu", "x" },
            { "--gpu=-1" },
            { "--gpu=1x" },
            { "--golden-mode", "exact" },
            { "--death-test=" }
		};
		for (std::vector<std::string> arguments : badCommandLines)
		{
			CAPTURE(arguments.front());
			TestOptions options;
			std::string error;
			CHECK_FALSE(ParseTestCommandLine(TestBinary::Engine, arguments, options, error));
			CHECK_FALSE(error.empty());
		}
	}

	TEST_CASE("Testing: a flag of the other test binary is left for doctest")
	{
		std::vector<std::string> arguments = { "--rpc-coverage-report=report.json" };
		TestOptions options;
		std::string error;

		REQUIRE(ParseTestCommandLine(TestBinary::Engine, arguments, options, error));
		CHECK(arguments.size() == 1);
		CHECK(options.RpcCoverageReport.empty());
	}
}
