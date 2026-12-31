#include "SdlGpuFlushPolicy.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

static unsigned checks = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) { \
    std::fprintf(stderr, "FAIL %u: %s\n", __LINE__, #condition); return 1; } } while (0)

int main()
{
    using namespace SdlGpuFlushPolicy;
    CHECK(AutomaticLimit(true, "vulkan", true, 8192) == DiscreteVulkanLimit);
    CHECK(AutomaticLimit(true, "vulkan", true, 16383) == DiscreteVulkanLimit);
    CHECK(AutomaticLimit(true, "vulkan", true, 16384) == 8);
    CHECK(AutomaticLimit(true, "vulkan", true, 32768) == LargeMemoryVulkanLimit);
    CHECK(AutomaticLimit(true, "vulkan", true, 8191) == LegacyLimit);
    CHECK(AutomaticLimit(true, "vulkan", true, 0) == LegacyLimit);
    CHECK(AutomaticLimit(true, "vulkan", true, -1) == LegacyLimit);
    CHECK(AutomaticLimit(true, "vulkan", false, 16384) == LegacyLimit);
    CHECK(AutomaticLimit(false, "vulkan", true, 16384) == LegacyLimit);
    const char *backends[] = {nullptr, "", "direct3d12", "metal", "software", "Vulkan"};
    for (const char *backend : backends)
        CHECK(AutomaticLimit(true, backend, true, 16384) == LegacyLimit);
    for (const char *overrideValue : {"0", "3", "4", "5", "1", "", "-1", "17ignored"}) {
        const unsigned original = static_cast<unsigned>(std::strtoul(overrideValue, nullptr, 10));
        CHECK(Select(true, "vulkan", true, 16384, overrideValue) == original);
        CHECK(Select(false, "metal", false, 0, overrideValue) == original);
    }
    CHECK(Select(true, "vulkan", true, 16384, nullptr) == LargeMemoryVulkanLimit);
    CHECK(Select(true, "vulkan", false, 16384, nullptr) == LegacyLimit);
    CHECK(Select(false, "direct3d12", true, 16384, nullptr) == LegacyLimit);
    std::printf("GPU flush policy: %u checks; advertised discrete Linux Vulkan/RAM gate and exact overrides\n", checks);
}
