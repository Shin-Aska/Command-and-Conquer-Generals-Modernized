// Bound mid-frame submissions using the selected device, while retaining explicit overrides.
#pragma once
#include <cstdlib>
#include <cstring>

namespace SdlGpuFlushPolicy {
// Counts of unfinished mid-frame GPU submissions. When a new submission puts
// us over the limit, the CPU waits for the oldest one. More overlap can avoid
// stalls, but each pending submission holds command buffers and upload memory.
constexpr unsigned ConservativeSubmissionLimit = 3;
constexpr unsigned DefaultVulkanSubmissionLimit = 5;
// The Helix volley ran nearly as fast at eight as at fourteen on the RTX 4060.
constexpr unsigned MaxAutomaticSubmissionLimit = 8;

constexpr int DefaultSubmissionRamThresholdMiB = 8 * 1024;
constexpr int DefaultSubmissionVramThresholdMiB = 4 * 1024;
constexpr int HighSubmissionRamThresholdMiB = 16 * 1024;
constexpr int HighSubmissionVramThresholdMiB = 8 * 1024;
// The 8 GiB RTX 4060 exposes 8188 MiB to Vulkan. Allow only that measured shortfall.
constexpr int VramReportingAllowanceMiB = 4;

inline unsigned AutomaticLimit(const char *backend, bool discrete, int systemRamMiB, int vramMiB)
{
    if (!backend || std::strcmp(backend, "vulkan") != 0 || !discrete)
        return ConservativeSubmissionLimit;
    if (systemRamMiB >= HighSubmissionRamThresholdMiB &&
        vramMiB >= HighSubmissionVramThresholdMiB - VramReportingAllowanceMiB)
        return MaxAutomaticSubmissionLimit;
    if (systemRamMiB >= DefaultSubmissionRamThresholdMiB &&
        vramMiB >= DefaultSubmissionVramThresholdMiB - VramReportingAllowanceMiB)
        return DefaultVulkanSubmissionLimit;
    return ConservativeSubmissionLimit;
}

inline unsigned Select(const char *backend, bool discrete, int systemRamMiB, int vramMiB,
    const char *explicitLimit)
{
    // Preserve the original strtoul semantics, including explicit 0 and empty values.
    return explicitLimit ? static_cast<unsigned>(std::strtoul(explicitLimit, nullptr, 10)) :
        AutomaticLimit(backend, discrete, systemRamMiB, vramMiB);
}
}
