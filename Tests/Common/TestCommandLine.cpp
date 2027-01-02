#include "Common/TestCommandLine.h"

#include <charconv>
#include <string_view>
#include <utility>

namespace Banal::Testing
{

	static bool ParseGpuIndex(std::string_view text, int32_t& outIndex)
	{
		const char* end = text.data() + text.size();
		const auto [position, error] = std::from_chars(text.data(), end, outIndex);
		return error == std::errc{} && position == end && outIndex >= 0;
	}

	static bool IsValueFlag(TestBinary binary, std::string_view name)
	{
		if (name == "--death-test") return binary == TestBinary::Engine;
		if (name == "--rpc-coverage-report") return binary == TestBinary::Editor;
		return name == "--gpu" || name == "--golden-mode" || name == "--update-goldens";
	}

	static bool ApplyValue(std::string_view name, std::string value, TestOptions& outOptions)
	{
		if (value.empty()) return false;
		if (name == "--gpu") return ParseGpuIndex(value, outOptions.GpuIndex);
		if (name == "--golden-mode")
		{
			outOptions.Goldens = value == "loose" ? GoldenMode::Loose : GoldenMode::Strict;
			return value == "loose" || value == "strict";
		}

		std::string& target = name == "--update-goldens" ? outOptions.UpdateGoldensDirectory
			: name == "--death-test"                     ? outOptions.DeathTest
														 : outOptions.RpcCoverageReport;
		target = std::move(value);
		return true;
	}

	bool ParseTestCommandLine(TestBinary binary, std::vector<std::string>& arguments, TestOptions& outOptions, std::string& outError)
	{
		std::vector<std::string> remaining;
		for (size_t i = 0; i < arguments.size(); i++)
		{
			const std::string& argument = arguments[i];
			if (argument == "--list-gpus")
			{
				outOptions.ListGpus = true;
				continue;
			}

			const size_t separator = argument.find('=');
			const std::string name = argument.substr(0, separator);
			if (!IsValueFlag(binary, name))
			{
				remaining.push_back(argument);
				continue;
			}

			std::string value;
			if (separator != std::string::npos)
			{
				value = argument.substr(separator + 1);
			}
			else if (i + 1 < arguments.size())
			{
				value = arguments[++i];
			}
			if (!ApplyValue(name, std::move(value), outOptions))
			{
				outError = "Invalid or missing value for '" + name + "'";
				return false;
			}
		}
		arguments = std::move(remaining);
		return true;
	}

}
