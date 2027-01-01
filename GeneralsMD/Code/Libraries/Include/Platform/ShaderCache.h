// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The game's Vulkan SPIR-V cache. Device shaders and native pipelines still
// belong to the live renderer. Only source compilation runs on the worker.
namespace ShaderCache
{
    struct Statistics
    {
        unsigned Hits, Compiled, Written, WriteErrors;
    };
    struct Inventory
    {
        unsigned Files = 0;
        unsigned long long Bytes = 0;
    };
    struct Progress
    {
        unsigned Done, Total, Compiled, Failed;
        bool Running;
    };

    // Open before creating the device, close after the renderer has stopped.
    bool Open(const char *userData);
    void Close();
    bool Available();
    Statistics Stats();
    Inventory Inspect();

    // Snapshot the current session's sources and the renderer's warmup list.
    // Call from the UI thread. Cancel waits only for the current entry.
    bool Start(bool rebuild);
    Progress Poll();
    void Cancel();
}
