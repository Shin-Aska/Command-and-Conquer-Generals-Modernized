#pragma once

#include <cstddef>
#include <string>
#include <vector>

// Startup owns this snapshot. Options edits the next launch's preference only.
struct GraphicsAdapters
{
	struct Device {
		std::string id;
		std::string name;
	};
	std::vector<Device> devices;
	std::string preferred;
	std::string activeId;
	std::string activeName;

	static GraphicsAdapters &current()
	{
		static GraphicsAdapters adapters;
		return adapters;
	}

	// The first combo entry is Automatic. A disconnected GPU has no index.
	int indexOf(const std::string &id) const
	{
		if (id.empty()) return 0;
		for (std::size_t i = 0; i < devices.size(); ++i)
			if (devices[i].id == id) return int(i) + 1;
		return -1;
	}

	// Some drivers append a chip codename in parentheses. Keep it in the
	// active GPU note, where text wraps, and leave the model in the picker.
	static std::string model(const std::string &name)
	{
		const auto suffix = name.rfind(" (");
		if (suffix != std::string::npos && suffix > 0 && name.back() == ')')
			return name.substr(0, suffix);
		return name;
	}

	std::string label(const Device &device, bool fullName = false) const
	{
		// Identical models may even share the start of their UUID. Number by
		// UUID so enumeration order cannot change the labels between launches.
		const std::string shortName = model(device.name);
		const auto &name = fullName ? device.name : shortName;
		int matches = 0, number = 1;
		for (const auto &other : devices) {
			if (model(other.name) != shortName) continue;
			++matches;
			if (other.id < device.id) ++number;
		}
		return matches < 2 ? name : "#" + std::to_string(number) + " " + name;
	}

	std::string activeLabel() const
	{
		const int index = indexOf(activeId);
		return index > 0 ? label(devices[index - 1], true) : activeName;
	}
};
