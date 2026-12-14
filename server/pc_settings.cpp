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

#include "pc_settings.h"

#include "utils/xdg_base_directory.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <nlohmann/json.hpp>

namespace wivrn
{
namespace
{

// Calls f(name, member) for every key
template <typename F>
void for_each_key(F && f)
{
	f("bitrate_bps", &pc_settings::bitrate_bps);
	f("preferred_refresh_rate", &pc_settings::preferred_refresh_rate);
	f("minimum_refresh_rate", &pc_settings::minimum_refresh_rate);
	f("fps_divider", &pc_settings::fps_divider);
	f("foveation_strength", &pc_settings::foveation_strength);
	f("body_parts", &pc_settings::body_parts);
}

bool offered(double rate, std::span<const float> available_refresh_rates)
{
	return std::ranges::contains(available_refresh_rates, static_cast<float>(rate));
}

bool valid_rate(double rate, std::span<const float> available_refresh_rates)
{
	if (rate == 0)
		return true;
	if (available_refresh_rates.empty())
		return rate >= 30 and rate <= 240;
	return offered(rate, available_refresh_rates);
}

// Range of the keys that do not depend on the headset.
// All comparisons are false for NaN.
bool in_range(const std::string & key, double v)
{
	if (key == "bitrate_bps")
		return v >= 5'000'000 and v <= 800'000'000;
	if (key == "fps_divider")
		return v == 1 or v == 2;
	if (key == "foveation_strength")
		return v >= 0 and v <= 0.80;
	if (key == "body_parts")
		return v <= 0xff;
	return false;
}

bool is_rate_key(const std::string & key)
{
	return key == "preferred_refresh_rate" or key == "minimum_refresh_rate";
}

void override_settings(const pc_settings & pc, from_headset::settings_changed & settings, std::span<const float> available_refresh_rates)
{
	if (pc.bitrate_bps)
		settings.bitrate_bps = *pc.bitrate_bps;

	auto rate = [&](const std::optional<double> & from, float & to) {
		if (from and (*from == 0 or offered(*from, available_refresh_rates)))
			to = *from;
	};
	rate(pc.preferred_refresh_rate, settings.preferred_refresh_rate);
	rate(pc.minimum_refresh_rate, settings.minimum_refresh_rate);

	if (pc.fps_divider)
		settings.fps_divider = *pc.fps_divider;
	// In automatic mode the frame rate is never divided, but the compositor
	// still multiplies it by the divider to report the display rate
	if (settings.preferred_refresh_rate == 0)
		settings.fps_divider = 1;

	if (pc.body_parts)
		settings.enabled_body_parts = *pc.body_parts;
}

pc_settings load(const std::filesystem::path & path)
{
	pc_settings result;

	std::ifstream file(path);
	if (not file)
		return result;

	auto json = nlohmann::json::parse(file, nullptr, false);
	if (not json.is_object())
	{
		std::cerr << "Ignoring invalid PC settings file " << path << std::endl;
		return result;
	}

	for_each_key([&]<typename T>(const char * key, std::optional<T> pc_settings::* member) {
		auto it = json.find(key);
		if (it == json.end())
			return;

		bool type_ok = std::is_same_v<T, double> ? it->is_number() : it->is_number_unsigned();
		if (type_ok)
		{
			double v = it->template get<double>();
			// Rates were checked against a headset when they were set
			if (is_rate_key(key) ? v >= 0 and std::isfinite(v) : in_range(key, v))
			{
				result.*member = static_cast<T>(v);
				return;
			}
		}
		std::cerr << "Ignoring invalid PC setting " << key << std::endl;
	});

	return result;
}

} // namespace

std::map<std::string, pc_value> pc_settings::values() const
{
	std::map<std::string, pc_value> result;
	for_each_key([&](const char * key, auto member) {
		if (this->*member)
			result.emplace(key, *(this->*member));
	});
	return result;
}

bool pc_settings::is_live(std::string_view key)
{
	// The stream size is fixed when the session starts
	return key != "foveation_strength";
}

void pc_settings::apply(from_headset::headset_info_packet & info) const
{
	override_settings(*this, info.settings, info.available_refresh_rates);

	if (foveation_strength)
	{
		const float scale = 1 - *foveation_strength;
		info.stream_eye_width = info.render_eye_width * scale;
		info.stream_eye_height = info.render_eye_height * scale;
	}
}

void pc_settings::merge(from_headset::settings_changed & settings, std::span<const float> available_refresh_rates) const
{
	override_settings(*this, settings, available_refresh_rates);
}

std::filesystem::path pc_settings_store::default_path()
{
	return xdg_config_home() / "wivrn" / "pc-settings.json";
}

pc_settings_store::pc_settings_store(std::filesystem::path path) :
        path(std::move(path)),
        settings(load(this->path))
{
}

pc_settings pc_settings_store::get() const
{
	std::lock_guard lock(mutex);
	return settings;
}

void pc_settings_store::reload()
{
	std::lock_guard lock(mutex);
	settings = load(path);
}

from_headset::headset_info_packet pc_settings_store::headset_info() const
{
	std::lock_guard lock(mutex);
	return headset;
}

from_headset::settings_changed pc_settings_store::headset_settings() const
{
	std::lock_guard lock(mutex);
	return headset.settings;
}

void pc_settings_store::set_headset_info(const from_headset::headset_info_packet & info)
{
	std::lock_guard lock(mutex);
	headset = info;
}

void pc_settings_store::set_headset_settings(const from_headset::settings_changed & settings_changed)
{
	std::lock_guard lock(mutex);
	headset.settings = settings_changed;
}

pc_settings_store & server_pc_settings()
{
	static pc_settings_store store;
	return store;
}

std::optional<pc_settings_store::error> pc_settings_store::set(const std::map<std::string, value> & values, std::span<const float> available_refresh_rates)
{
	std::lock_guard lock(mutex);
	pc_settings next = settings;

	for (const auto & [name, v]: values)
	{
		const char * problem = "unknown key";
		for_each_key([&]<typename T>(const char * key, std::optional<T> pc_settings::* member) {
			if (name != key)
				return;

			const T * typed = std::get_if<T>(&v);
			if (not typed)
				problem = "wrong type";
			else if (is_rate_key(name) ? valid_rate(*typed, available_refresh_rates) : in_range(name, *typed))
			{
				next.*member = *typed;
				problem = nullptr;
			}
			else
				problem = "value out of range";
		});

		if (problem)
			return error{error::kind::invalid_setting, name + ": " + problem};
	}

	return commit(next);
}

std::optional<pc_settings_store::error> pc_settings_store::reset(const std::vector<std::string> & keys)
{
	std::lock_guard lock(mutex);
	pc_settings next = keys.empty() ? pc_settings{} : settings;

	for (const auto & name: keys)
	{
		bool known = false;
		for_each_key([&](const char * key, auto member) {
			if (name != key)
				return;
			(next.*member).reset();
			known = true;
		});

		if (not known)
			return error{error::kind::invalid_setting, name + ": unknown key"};
	}

	if (next == settings)
		return std::nullopt;

	return commit(next);
}

// Must be called with the mutex held
std::optional<pc_settings_store::error> pc_settings_store::commit(const pc_settings & next)
{
	nlohmann::json json = nlohmann::json::object();
	for_each_key([&](const char * key, auto member) {
		if (next.*member)
			json[key] = *(next.*member);
	});

	std::filesystem::path path_new = path;
	path_new += ".new";

	std::error_code ec;
	std::filesystem::create_directories(path.parent_path(), ec);

	{
		std::ofstream file(path_new);
		file << json.dump(1, '\t') << '\n';
		file.close();
		if (not file)
		{
			std::filesystem::remove(path_new, ec);
			return error{error::kind::save_failed, "cannot write " + path_new.string()};
		}
	}

	std::filesystem::rename(path_new, path, ec);
	if (ec)
	{
		auto message = "cannot write " + path.string() + ": " + ec.message();
		std::filesystem::remove(path_new, ec);
		return error{error::kind::save_failed, message};
	}

	settings = next;
	return std::nullopt;
}

} // namespace wivrn
