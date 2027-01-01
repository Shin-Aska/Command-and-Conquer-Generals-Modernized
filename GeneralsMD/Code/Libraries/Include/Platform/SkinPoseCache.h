// Copyright 2026 Generals Modernized contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Skinning.h"
#include <cstring>
#include <deque>
#include <unordered_map>
#include <vector>

namespace Skinning {
// Pose snapshots are per instance and render frame. A turret, an attachment
// or an animation may move between two passes even on the same logic tick.
class PoseCache {
public:
    struct Entry {
        uint64_t source = 0;
        std::vector<Bone> pose;
        Stream gpu;
        bool fromCpu = false;
    };

    void begin(Frame frame)
    {
        const bool sameDevice = frame.device == current.device && frame.scene == current.scene;
        if (sameDevice && frame.picture == current.picture) return;
        const bool consecutive = sameDevice && frame.picture == current.picture + 1;
        // Drop idle allocations after a map change or when a large army leaves.
        if (!consecutive || frame.picture % 120 == 0) {
            while (slots.size() > (consecutive ? active : 0)) slots.pop_back();
        }
        active = 0;
        byInstance.clear();
        current = frame;
    }

    Entry *get(unsigned instance, uint64_t source, const Bone *pose, unsigned count, bool &hit)
    {
        hit = false;
        if (!count || count > 512 || !pose) return nullptr;
        const auto it = byInstance.find(instance);
        if (it != byInstance.end()) {
            auto *entry = it->second;
            if (entry->source == source && entry->pose.size() == count &&
                std::memcmp(entry->pose.data(), pose, count * sizeof(Bone)) == 0) {
                hit = true;
                return entry;
            }
        }
        // Never replace a slot that another queued draw can still reference.
        if (active >= 2048) return nullptr;
        if (active == slots.size()) slots.emplace_back();
        auto &entry = slots[active++];
        entry.source = source;
        entry.pose.assign(pose, pose + count);
        entry.gpu = {};
        entry.fromCpu = false;
        byInstance[instance] = &entry;
        return &entry;
    }

private:
    Frame current{};
    size_t active = 0;
    std::deque<Entry> slots;
    std::unordered_map<unsigned, Entry *> byInstance;
};
}
