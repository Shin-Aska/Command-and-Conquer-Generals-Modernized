// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <vector>

namespace ShaderCache
{
    // The active profile's Vulkan directory, including its trailing separator.
    const char *Directory();
    // The stage also identifies the language and target environment.
    enum class Target { Vertex, Fragment, Compute, RayQuery };
    void Register(Target target, const std::string &source);
    bool CompileUncached(Target target, const std::string &source,
        std::vector<unsigned char> &spirv, std::string &log);
}
