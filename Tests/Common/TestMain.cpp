#define DOCTEST_CONFIG_IMPLEMENT
#include "Common/TestMain.h"

#include <doctest.h>
#include <vulkan/vulkan.h>

#include <cstdio>
#include <exception>
#include <string>
#include <vector>

#if BS_PLATFORM_WINDOWS
#include <windows.h>
#endif

namespace Banal::Testing
{

	static constexpr int ExitFailure = 1;
	static constexpr int ExitBadCommandLine = 2;

	static const char* GetDeviceTypeName(VkPhysicalDeviceType type)
	{
		if (type == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) return "discrete";
		if (type == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU) return "integrated";
		if (type == VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU) return "virtual";
		if (type == VK_PHYSICAL_DEVICE_TYPE_CPU) return "cpu";
		return "other";
	}

	static void PrintDevices(VkInstance instance)
	{
		uint32_t count = 0;
		if (vkEnumeratePhysicalDevices(instance, &count, nullptr) != VK_SUCCESS) return;
		std::vector<VkPhysicalDevice> devices(count);
		if (vkEnumeratePhysicalDevices(instance, &count, devices.data()) < VK_SUCCESS) return;

		for (uint32_t i = 0; i < count; i++)
		{
			VkPhysicalDeviceProperties properties = {};
			vkGetPhysicalDeviceProperties(devices[i], &properties);
			std::printf("%u: %s (%s)\n", i, properties.deviceName, GetDeviceTypeName(properties.deviceType));
		}
	}

	// Prints one line per Vulkan device, and nothing on a machine without Vulkan.
	static void ListGpus()
	{
#if BS_PLATFORM_WINDOWS
		// The loader is delay-loaded: calling into it when it is missing would end the process.
		if (!LoadLibraryW(L"vulkan-1.dll")) return;
#endif
		VkApplicationInfo applicationInfo = {};
		applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
		applicationInfo.apiVersion = VK_API_VERSION_1_3;
		VkInstanceCreateInfo createInfo = {};
		createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
		createInfo.pApplicationInfo = &applicationInfo;
#if BS_PLATFORM_MACOS
		// MoltenVK is only enumerated when portability drivers are asked for.
		const char* extension = VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME;
		createInfo.flags = VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
		createInfo.enabledExtensionCount = 1;
		createInfo.ppEnabledExtensionNames = &extension;
#endif
		VkInstance instance = VK_NULL_HANDLE;
		if (vkCreateInstance(&createInfo, nullptr, &instance) != VK_SUCCESS) return;
		PrintDevices(instance);
		vkDestroyInstance(instance, nullptr);
	}

	static int RunTestsUnguarded(TestBinary binary, int argc, const char* const* argv)
	{
		std::vector<std::string> arguments(argv + 1, argv + argc);
		TestOptions options;
		std::string error;
		if (!ParseTestCommandLine(binary, arguments, options, error))
		{
			std::fprintf(stderr, "%s\n", error.c_str());
			return ExitBadCommandLine;
		}
		if (options.ListGpus)
		{
			ListGpus();
			return 0;
		}
		if (!options.DeathTest.empty())
		{
			// The scenarios arrive with BS_CORE_VERIFY (milestone M1.1).
			std::fprintf(stderr, "Unknown death test '%s'\n", options.DeathTest.c_str());
			return ExitBadCommandLine;
		}

		std::vector<const char*> doctestArguments = { argv[0] };
		for (const std::string& argument : arguments)
		{
			doctestArguments.push_back(argument.c_str());
		}
		doctest::Context context(static_cast<int>(doctestArguments.size()), doctestArguments.data());
		return context.run();
	}

	int RunTests(TestBinary binary, int argc, const char* const* argv)
	{
		try
		{
			return RunTestsUnguarded(binary, argc, argv);
		}
		catch (const std::exception& exception)
		{
			std::fprintf(stderr, "Test executable failed: %s\n", exception.what());
			return ExitFailure;
		}
	}

}
