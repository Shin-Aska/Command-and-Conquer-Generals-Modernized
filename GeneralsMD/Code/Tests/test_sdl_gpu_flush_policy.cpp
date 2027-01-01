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
    // Pin the tuned submission counts separately from the rules that select them.
    CHECK(ConservativeSubmissionLimit == 3);
    CHECK(DefaultVulkanSubmissionLimit == 5);
    CHECK(MaxAutomaticSubmissionLimit == 8);

    // Both memory pools must qualify for a tier, even if the other has ample room.
    constexpr int ram8GiB = 8 * 1024;
    constexpr int ram16GiB = 16 * 1024;
    constexpr int vram4GiB = 4 * 1024;
    constexpr int vram8GiB = 8 * 1024;
    CHECK(AutomaticLimit("vulkan", true, ram8GiB - 1, vram8GiB) == ConservativeSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram8GiB, vram4GiB) == DefaultVulkanSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram8GiB, vram8GiB) == DefaultVulkanSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram16GiB - 1, vram8GiB) == DefaultVulkanSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram16GiB, vram4GiB) == DefaultVulkanSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram16GiB, vram8GiB) == MaxAutomaticSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, 32 * 1024, 2 * 1024) == ConservativeSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, 32 * 1024, 6 * 1024) == DefaultVulkanSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, 32 * 1024, 12 * 1024) == MaxAutomaticSubmissionLimit);

    // The RTX 4060 exposes 8188 MiB. Check the reporting allowance at both cutoffs.
    constexpr int reported4GiB = vram4GiB - 4;
    constexpr int reported8GiB = vram8GiB - 4;
    CHECK(AutomaticLimit("vulkan", true, ram16GiB, reported4GiB - 1) == ConservativeSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram16GiB, reported4GiB) == DefaultVulkanSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram16GiB, reported8GiB - 1) == DefaultVulkanSubmissionLimit);
    CHECK(AutomaticLimit("vulkan", true, ram16GiB, reported8GiB) == MaxAutomaticSubmissionLimit);

    for (int unknown : {0, -1}) {
        CHECK(AutomaticLimit("vulkan", true, unknown, vram8GiB) == ConservativeSubmissionLimit);
        CHECK(AutomaticLimit("vulkan", true, ram16GiB, unknown) == ConservativeSubmissionLimit);
    }
    CHECK(AutomaticLimit("vulkan", false, ram16GiB, vram8GiB) == ConservativeSubmissionLimit);
    const char *backends[] = {nullptr, "", "direct3d12", "metal", "software", "Vulkan"};
    for (const char *backend : backends)
        CHECK(AutomaticLimit(backend, true, ram16GiB, vram8GiB) == ConservativeSubmissionLimit);
    for (const char *overrideValue : {"0", "3", "4", "5", "1", "", "-1", "17ignored"}) {
        const unsigned original = static_cast<unsigned>(std::strtoul(overrideValue, nullptr, 10));
        CHECK(Select("vulkan", true, ram16GiB, vram8GiB, overrideValue) == original);
        CHECK(Select("metal", false, 0, 0, overrideValue) == original);
    }
    CHECK(Select("vulkan", true, ram16GiB, vram8GiB, nullptr) == MaxAutomaticSubmissionLimit);
    CHECK(Select("vulkan", true, ram8GiB, vram8GiB, nullptr) == DefaultVulkanSubmissionLimit);
    CHECK(Select("vulkan", true, ram16GiB, vram4GiB, nullptr) == DefaultVulkanSubmissionLimit);
    CHECK(Select("vulkan", true, ram16GiB, 0, nullptr) == ConservativeSubmissionLimit);
    CHECK(Select("vulkan", false, ram16GiB, vram8GiB, nullptr) == ConservativeSubmissionLimit);
    CHECK(Select("direct3d12", true, ram16GiB, vram8GiB, nullptr) == ConservativeSubmissionLimit);
    std::printf("GPU flush policy passed %u checks for device type, RAM, VRAM and overrides\n", checks);
}
