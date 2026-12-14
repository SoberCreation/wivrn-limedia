/*
 * WiVRn VR streaming
 * Copyright (C) 2026  wivrn-limedia contributors
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

// The settings the PC owns, see docs/pc-settings.md

#pragma once

#include "wivrn_packets.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace wivrn
{

// A D-Bus value: 'u', 'd', or monostate for any other type
using pc_value = std::variant<std::monostate, uint32_t, double>;

// A field that is not set means that the headset decides
struct pc_settings
{
	std::optional<uint32_t> bitrate_bps;
	std::optional<double> preferred_refresh_rate; // 0 means automatic
	std::optional<double> minimum_refresh_rate;
	std::optional<uint32_t> fps_divider;
	std::optional<double> foveation_strength; // 1 - stream size / render size
	std::optional<uint32_t> body_parts;

	bool operator==(const pc_settings &) const = default;

	// The keys that are set
	std::map<std::string, pc_value> values() const;

	// Whether a change of this key applies to a running session
	static bool is_live(std::string_view key);

	// Override the headset's values with the PC's
	void apply(from_headset::headset_info_packet & info) const;

	// Same for the settings the headset changes during the session.
	// A refresh rate missing from available_refresh_rates is not applied.
	void merge(from_headset::settings_changed & settings, std::span<const float> available_refresh_rates) const;
};

// Thread safe access to the settings and their file
class pc_settings_store
{
public:
	using value = pc_value;

	struct error
	{
		enum class kind
		{
			invalid_setting,
			save_failed,
		};
		kind type;
		std::string message;
	};

	static std::filesystem::path default_path();

	// Reads the file if it exists, invalid entries are dropped
	explicit pc_settings_store(std::filesystem::path path = default_path());

	pc_settings get() const;

	// Reads the file again. The Monado process has its own copy of the store
	// and does not see the changes the main process makes.
	void reload();

	// The headset's own values, without the PC's, so that a key can be given
	// back to the headset
	from_headset::headset_info_packet headset_info() const;
	from_headset::settings_changed headset_settings() const;
	void set_headset_info(const from_headset::headset_info_packet & info);
	void set_headset_settings(const from_headset::settings_changed & settings);

	// Both are all or nothing: on error, neither the settings nor the file change
	std::optional<error> set(const std::map<std::string, value> & values, std::span<const float> available_refresh_rates);
	// An empty list resets every key
	std::optional<error> reset(const std::vector<std::string> & keys);

private:
	std::optional<error> commit(const pc_settings & next);

	mutable std::mutex mutex;
	const std::filesystem::path path;
	pc_settings settings;
	from_headset::headset_info_packet headset{};
};

// The store of this server, loaded on first use. The Monado process inherits a
// copy of it when it is forked.
pc_settings_store & server_pc_settings();

} // namespace wivrn
