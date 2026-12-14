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

// Usage: pc-settings-test [folder]
// Writes in folder/pc-settings-test (default: the current directory), which is removed first.

#include "pc_settings.h"

#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>

using namespace wivrn;
using value = pc_settings_store::value;

static int checks = 0;
static int failures = 0;

#define CHECK(x)                                                                            \
	do                                                                                  \
	{                                                                                   \
		++checks;                                                                   \
		if (not(x))                                                                 \
		{                                                                           \
			++failures;                                                         \
			std::cerr << __FILE__ << ":" << __LINE__ << ": FAIL " << #x << "\n"; \
		}                                                                           \
	} while (false)

static const std::vector<float> rates{72, 90, 120};

static from_headset::settings_changed headset_settings()
{
	return {
	        .preferred_refresh_rate = 90,
	        .minimum_refresh_rate = 72,
	        .fps_divider = 1,
	        .bitrate_bps = 50'000'000,
	        .mirror_gamepad = true,
	        .enabled_body_parts = 0xff,
	};
}

static from_headset::headset_info_packet headset_info()
{
	from_headset::headset_info_packet info{};
	info.render_eye_width = 2000;
	info.render_eye_height = 2200;
	info.stream_eye_width = 1000;
	info.stream_eye_height = 1100;
	info.available_refresh_rates = rates;
	info.settings = headset_settings();
	return info;
}

static void test_merge()
{
	std::cout << "merge\n";

	auto settings = headset_settings();
	pc_settings{}.merge(settings, rates);
	CHECK(settings.preferred_refresh_rate == 90);
	CHECK(settings.minimum_refresh_rate == 72);
	CHECK(settings.fps_divider == 1);
	CHECK(settings.bitrate_bps == 50'000'000);
	CHECK(settings.enabled_body_parts == 0xff);

	const pc_settings pc{
	        .bitrate_bps = 100'000'000,
	        .preferred_refresh_rate = 120,
	        .minimum_refresh_rate = 0,
	        .fps_divider = 2,
	        .body_parts = 9,
	};
	pc.merge(settings, rates);
	CHECK(settings.preferred_refresh_rate == 120);
	CHECK(settings.minimum_refresh_rate == 0);
	CHECK(settings.fps_divider == 2);
	CHECK(settings.bitrate_bps == 100'000'000);
	CHECK(settings.enabled_body_parts == 9);
	CHECK(settings.mirror_gamepad);

	// Rates this headset does not offer: the headset keeps its own
	settings = headset_settings();
	pc_settings{.preferred_refresh_rate = 144, .minimum_refresh_rate = 80}.merge(settings, rates);
	CHECK(settings.preferred_refresh_rate == 90);
	CHECK(settings.minimum_refresh_rate == 72);
}

static void test_auto_divider()
{
	std::cout << "automatic refresh rate and fps_divider\n";

	// Both from the PC
	auto settings = headset_settings();
	pc_settings{.preferred_refresh_rate = 0, .fps_divider = 2}.merge(settings, rates);
	CHECK(settings.preferred_refresh_rate == 0);
	CHECK(settings.fps_divider == 1);

	// Automatic from the PC, divider from the headset
	settings = headset_settings();
	settings.fps_divider = 2;
	pc_settings{.preferred_refresh_rate = 0}.merge(settings, rates);
	CHECK(settings.fps_divider == 1);

	// Divider from the PC, automatic from the headset
	settings = headset_settings();
	settings.preferred_refresh_rate = 0;
	pc_settings{.fps_divider = 2}.merge(settings, rates);
	CHECK(settings.fps_divider == 1);

	// Both from the headset
	settings = headset_settings();
	settings.preferred_refresh_rate = 0;
	settings.fps_divider = 2;
	pc_settings{}.merge(settings, rates);
	CHECK(settings.fps_divider == 1);

	// An unoffered PC rate leaves the headset's automatic mode in place
	settings = headset_settings();
	settings.preferred_refresh_rate = 0;
	pc_settings{.preferred_refresh_rate = 144, .fps_divider = 2}.merge(settings, rates);
	CHECK(settings.fps_divider == 1);

	auto info = headset_info();
	pc_settings{.preferred_refresh_rate = 0, .fps_divider = 2}.apply(info);
	CHECK(info.settings.preferred_refresh_rate == 0);
	CHECK(info.settings.fps_divider == 1);
}

static void test_apply()
{
	std::cout << "apply\n";

	auto info = headset_info();
	pc_settings{}.apply(info);
	CHECK(info.stream_eye_width == 1000);
	CHECK(info.stream_eye_height == 1100);
	CHECK(info.settings.bitrate_bps == 50'000'000);

	const pc_settings pc{
	        .bitrate_bps = 100'000'000,
	        .preferred_refresh_rate = 72,
	        .foveation_strength = 0.25,
	};
	pc.apply(info);
	CHECK(info.render_eye_width == 2000);
	CHECK(info.render_eye_height == 2200);
	CHECK(info.stream_eye_width == 1500);
	CHECK(info.stream_eye_height == 1650);
	CHECK(info.settings.bitrate_bps == 100'000'000);
	CHECK(info.settings.preferred_refresh_rate == 72);
	CHECK(info.settings.minimum_refresh_rate == 72);

	// Applying again changes nothing, reconnects rely on it
	pc.apply(info);
	CHECK(info.stream_eye_width == 1500);
	CHECK(info.stream_eye_height == 1650);

	pc_settings{.foveation_strength = 0}.apply(info);
	CHECK(info.stream_eye_width == 2000);
	CHECK(info.stream_eye_height == 2200);
}

static bool refused(pc_settings_store & store, const std::string & key, value v, std::span<const float> available = rates)
{
	auto before = store.get();
	auto result = store.set({{key, v}}, available);
	return result and result->type == pc_settings_store::error::kind::invalid_setting and result->message.starts_with(key + ": ") and store.get() == before;
}

static bool accepted(pc_settings_store & store, const std::string & key, value v, std::span<const float> available = rates)
{
	return not store.set({{key, v}}, available);
}

static void test_ranges(const std::filesystem::path & dir)
{
	std::cout << "range refusal\n";

	pc_settings_store store(dir / "ranges.json");
	const double nan = std::numeric_limits<double>::quiet_NaN();

	CHECK(refused(store, "bitrate_bps", 4'999'999u));
	CHECK(refused(store, "bitrate_bps", 800'000'001u));
	CHECK(refused(store, "bitrate_bps", 50'000'000.));
	CHECK(accepted(store, "bitrate_bps", 5'000'000u));
	CHECK(accepted(store, "bitrate_bps", 800'000'000u));

	for (const char * key: {"preferred_refresh_rate", "minimum_refresh_rate"})
	{
		CHECK(refused(store, key, 80.));
		CHECK(refused(store, key, -1.));
		CHECK(refused(store, key, nan));
		CHECK(refused(store, key, 90u));
		CHECK(accepted(store, key, 0.));
		CHECK(accepted(store, key, 90.));
		// No headset yet
		CHECK(refused(store, key, 29., {}));
		CHECK(refused(store, key, 241., {}));
		CHECK(refused(store, key, nan, {}));
		CHECK(accepted(store, key, 0., {}));
		CHECK(accepted(store, key, 30., {}));
		CHECK(accepted(store, key, 240., {}));
	}

	CHECK(refused(store, "fps_divider", 0u));
	CHECK(refused(store, "fps_divider", 3u));
	CHECK(refused(store, "fps_divider", 1.));
	CHECK(accepted(store, "fps_divider", 1u));
	CHECK(accepted(store, "fps_divider", 2u));

	CHECK(refused(store, "foveation_strength", -0.01));
	CHECK(refused(store, "foveation_strength", 0.81));
	CHECK(refused(store, "foveation_strength", nan));
	CHECK(refused(store, "foveation_strength", 0u));
	CHECK(accepted(store, "foveation_strength", 0.));
	CHECK(accepted(store, "foveation_strength", 0.80));

	CHECK(refused(store, "body_parts", 256u));
	CHECK(refused(store, "body_parts", value{}));
	CHECK(accepted(store, "body_parts", 0u));
	CHECK(accepted(store, "body_parts", 255u));

	CHECK(refused(store, "resolution_scale", 1.0));
	CHECK(refused(store, "no_such_key", 1u));

	// All or nothing
	auto before = store.get();
	CHECK(store.set({{"bitrate_bps", 60'000'000u}, {"fps_divider", 3u}}, rates));
	CHECK(store.get() == before);
	CHECK(store.reset({"bitrate_bps", "no_such_key"}));
	CHECK(store.get() == before);
}

static void test_save_load(const std::filesystem::path & dir)
{
	std::cout << "save and load\n";

	setenv("XDG_CONFIG_HOME", dir.c_str(), 1);
	const auto path = dir / "wivrn" / "pc-settings.json";
	CHECK(pc_settings_store::default_path() == path);

	const pc_settings expected{
	        .bitrate_bps = 123'456'789,
	        .preferred_refresh_rate = 90,
	        .minimum_refresh_rate = 72,
	        .fps_divider = 2,
	        .foveation_strength = 0.35,
	        .body_parts = 5,
	};
	{
		pc_settings_store store;
		CHECK(store.get() == pc_settings{});
		CHECK(not store.set({
		                            {"bitrate_bps", 123'456'789u},
		                            {"preferred_refresh_rate", 90.},
		                            {"minimum_refresh_rate", 72.},
		                            {"fps_divider", 2u},
		                            {"foveation_strength", 0.35},
		                            {"body_parts", 5u},
		                    },
		                    rates));
		CHECK(store.get() == expected);
	}
	CHECK(std::filesystem::exists(path));
	CHECK(not std::filesystem::exists(path.string() + ".new"));
	CHECK(pc_settings_store{}.get() == expected);

	{
		pc_settings_store store;
		CHECK(not store.reset({"bitrate_bps", "body_parts"}));
	}
	auto partial = expected;
	partial.bitrate_bps.reset();
	partial.body_parts.reset();
	CHECK(pc_settings_store{}.get() == partial);

	{
		pc_settings_store store;
		CHECK(not store.reset({}));
	}
	CHECK(pc_settings_store{}.get() == pc_settings{});

	// Broken file, then bad entries next to a good one
	std::ofstream(path) << "{";
	CHECK(pc_settings_store{}.get() == pc_settings{});
	std::ofstream(path) << R"({"bitrate_bps": -1, "fps_divider": 7, "body_parts": "all", "preferred_refresh_rate": 90, "future_key": 1})";
	CHECK((pc_settings_store{}.get() == pc_settings{.preferred_refresh_rate = 90}));

	// The file cannot be written: nothing changes
	std::ofstream(dir / "not_a_folder") << "";
	pc_settings_store store(dir / "not_a_folder" / "pc-settings.json");
	auto result = store.set({{"fps_divider", 2u}}, rates);
	CHECK(result and result->type == pc_settings_store::error::kind::save_failed);
	CHECK(store.get() == pc_settings{});
}

static void test_server_state(const std::filesystem::path & dir)
{
	std::cout << "values, reload and the headset's own values\n";

	CHECK(pc_settings{}.values().empty());
	const auto values = pc_settings{.bitrate_bps = 30'000'000, .foveation_strength = 0.5}.values();
	CHECK(values.size() == 2);
	CHECK(values.at("bitrate_bps") == value{30'000'000u});
	CHECK(values.at("foveation_strength") == value{0.5});

	CHECK(pc_settings::is_live("bitrate_bps"));
	CHECK(not pc_settings::is_live("foveation_strength"));

	// What another process saved
	pc_settings_store store(dir / "reload.json");
	pc_settings_store other(dir / "reload.json");
	CHECK(not other.set({{"fps_divider", 2u}}, rates));
	CHECK(store.get() == pc_settings{});
	store.reload();
	CHECK(store.get().fps_divider == 2);
	CHECK(not other.reset({}));
	store.reload();
	CHECK(store.get() == pc_settings{});

	store.set_headset_info(headset_info());
	CHECK(store.headset_info().stream_eye_width == 1000);
	CHECK(store.headset_settings().bitrate_bps == 50'000'000);
	auto changed = headset_settings();
	changed.bitrate_bps = 60'000'000;
	store.set_headset_settings(changed);
	CHECK(store.headset_settings().bitrate_bps == 60'000'000);
	CHECK(store.headset_info().stream_eye_width == 1000);
}

int main(int argc, char ** argv)
{
	const auto dir = std::filesystem::absolute(argc > 1 ? argv[1] : ".") / "pc-settings-test";
	std::filesystem::remove_all(dir);
	std::filesystem::create_directories(dir);

	test_merge();
	test_auto_divider();
	test_apply();
	test_ranges(dir);
	test_save_load(dir);
	test_server_state(dir);

	std::cout << checks << " checks, " << failures << " failures\n";
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
