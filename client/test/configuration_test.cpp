/*
 * WiVRn VR streaming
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

// Test of the settings the PC owns, without a headset or a running client:
//   configuration-test <empty directory>
// configuration.cpp is linked as it is. The few parts of the client it calls are
// replaced here: an application that only holds a configuration path, and a
// headset which supports everything.

#include "application.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <new>
#include <sstream>

bool xr::system::hand_tracking_supported() const
{
	return true;
}
xr::passthrough_type xr::system::passthrough_supported() const
{
	return xr::passthrough_type::color;
}
xr::face_tracker_type xr::system::face_tracker_supported() const
{
	return xr::face_tracker_type::fb;
}
xr::body_tracker_type xr::system::body_tracker_supported() const
{
	return xr::body_tracker_type::fb;
}
std::vector<float> xr::session::get_refresh_rates()
{
	return {72, 90, 120};
}

namespace
{
// Explicit instantiation may name a private member
struct config_path_tag
{
	using type = std::filesystem::path application::*;
	friend type member(config_path_tag);
};
struct eye_gaze_tag
{
	using type = bool application::*;
	friend type member(eye_gaze_tag);
};
template <typename Tag, typename Tag::type M>
struct expose
{
	friend typename Tag::type member(Tag)
	{
		return M;
	}
};
template struct expose<config_path_tag, &application::config_path>;
template struct expose<eye_gaze_tag, &application::eye_gaze_supported>;

// application::instance() is this zeroed storage, of which only the members used are set
struct fake_application : singleton<application>
{
	alignas(application) unsigned char storage[sizeof(application)]{};
};

int failures = 0;
int checks = 0;

void check(bool ok, const char * what, int line)
{
	++checks;
	if (not ok)
	{
		++failures;
		std::printf("FAIL line %d: %s\n", line, what);
	}
}
#define CHECK(...) check((__VA_ARGS__), #__VA_ARGS__, __LINE__)

std::filesystem::path directory;

std::string saved(configuration & config)
{
	config.save();
	std::ifstream file(directory / "client.json");
	std::stringstream s;
	s << file.rdbuf();
	return s.str();
}

wivrn::to_headset::settings_push every_key()
{
	return {
	        .bitrate_bps = 100'000'000,
	        .preferred_refresh_rate = 120,
	        .minimum_refresh_rate = 90,
	        .fps_divider = 2,
	        .foveation_strength = 0.25,
	        .body_parts = 9,
	        .resolution_scale = 2.0,
	        .codec = wivrn::to_headset::settings_push::codec_choice{wivrn::video_codec::h264},
	        .bit_depth = 8,
	        .forward_keyboard = true,
	        .forward_mouse = true,
	        .forward_gamepad = true,
	        .foveation_override = true,
	        .foveation_pitch = 0.5,
	        .foveation_distance = 10,
	        .supersampling = 1,
	        .sharpening = 2,
	        .high_power_mode = false,
	        .microphone = false,
	        .hand_tracking = false,
	        .eye_gaze = true,
	        .face_tracking = false,
	        .body_tracking = true,
	};
}

void check_headset_values(const configuration & config)
{
	CHECK(config.bitrate_bps == 30'000'000);
	CHECK(config.preferred_refresh_rate == 72);
	CHECK(not config.minimum_refresh_rate);
	CHECK(config.fps_divider == 1);
	CHECK(config.get_stream_scale() == config.get_default_stream_scale());
	CHECK(config.body_part_mask == 0x0f);
	CHECK(config.resolution_scale == 0.8f);
	CHECK(config.codec == wivrn::video_codec::av1);
	CHECK(config.bit_depth == 10);
	CHECK(not config.forward_keyboard);
	CHECK(not config.forward_mouse);
	CHECK(not config.forward_gamepad);
	CHECK(not config.override_foveation_enable);
	CHECK(config.override_foveation_pitch == -0.25f);
	CHECK(config.override_foveation_distance == 4);
	CHECK(config.openxr_post_processing.super_sampling == XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SUPER_SAMPLING_BIT_FB);
	CHECK(config.openxr_post_processing.sharpening == 0);
	CHECK(config.high_power_mode);
	CHECK(config.check_feature(feature::microphone));
	CHECK(config.check_feature(feature::hand_tracking));
	CHECK(not config.check_feature(feature::eye_gaze));
	CHECK(config.check_feature(feature::face_tracking));
	CHECK(not config.check_feature(feature::body_tracking));
}
} // namespace

int main(int argc, char ** argv)
{
	if (argc != 2)
	{
		std::printf("usage: %s <empty directory>\n", argv[0]);
		return EXIT_FAILURE;
	}
	directory = argv[1];
	std::filesystem::create_directories(directory);

	// never destroyed: the members of application are not constructed
	static fake_application app;
	new (&(application::instance().*member(config_path_tag{}))) std::filesystem::path(directory);
	application::instance().*member(eye_gaze_tag{}) = true;

	xr::system system;
	xr::session session;
	configuration config(system, session);

	// the headset's own settings, stream_scale left unset
	config.bitrate_bps = 30'000'000;
	config.preferred_refresh_rate = 72;
	config.body_part_mask = 0x0f;
	config.resolution_scale = 0.8;
	config.codec = wivrn::video_codec::av1;
	config.override_foveation_pitch = -0.25;
	config.override_foveation_distance = 4;
	config.openxr_post_processing.super_sampling = XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SUPER_SAMPLING_BIT_FB;
	config.set_feature(feature::microphone, true);
	config.set_feature(feature::hand_tracking, true);
	config.set_feature(feature::eye_gaze, false);
	config.set_feature(feature::face_tracking, true);
	config.set_feature(feature::body_tracking, false);

	const std::string headset_file = saved(config);
	CHECK(headset_file.find("\"bitrate_bps\":30000000") != std::string::npos);
	CHECK(headset_file.find("\"stream_scale\"") == std::string::npos);
	check_headset_values(config);
	CHECK(config.remote_keys().empty());

	// apply
	config.apply_remote(every_key());
	CHECK(config.remote_keys().size() == 23);
	CHECK(config.bitrate_bps == 100'000'000);
	CHECK(config.preferred_refresh_rate == 120);
	CHECK(config.minimum_refresh_rate == 90);
	CHECK(config.fps_divider == 2);
	CHECK(config.get_stream_scale() == 0.75f);
	CHECK(config.body_part_mask == 9);
	CHECK(config.resolution_scale == 2);
	CHECK(config.codec == wivrn::video_codec::h264);
	CHECK(config.bit_depth == 8);
	CHECK(config.forward_keyboard);
	CHECK(config.forward_mouse);
	CHECK(config.forward_gamepad);
	CHECK(config.override_foveation_enable);
	CHECK(config.override_foveation_pitch == 0.5f);
	CHECK(config.override_foveation_distance == 10);
	CHECK(config.openxr_post_processing.super_sampling == XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB);
	CHECK(config.openxr_post_processing.sharpening == XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SHARPENING_BIT_FB);
	CHECK(not config.high_power_mode);
	CHECK(not config.check_feature(feature::microphone));
	CHECK(not config.check_feature(feature::hand_tracking));
	CHECK(config.check_feature(feature::eye_gaze));
	CHECK(not config.check_feature(feature::face_tracking));
	CHECK(config.check_feature(feature::body_tracking));

	// save while applied: the file holds the headset's values
	CHECK(saved(config) == headset_file);

	// a second push keeps the first backup
	auto second = every_key();
	second.bitrate_bps = 150'000'000;
	second.minimum_refresh_rate = 0;
	second.codec = wivrn::to_headset::settings_push::codec_choice{};
	second.supersampling = 0;
	config.apply_remote(second);
	CHECK(config.bitrate_bps == 150'000'000);
	CHECK(not config.minimum_refresh_rate);
	CHECK(not config.codec);
	CHECK(config.openxr_post_processing.super_sampling == 0);
	CHECK(config.remote_keys().size() == 23);
	CHECK(saved(config) == headset_file);

	// a key the PC no longer sets goes back to the headset
	config.apply_remote({.bitrate_bps = 60'000'000});
	CHECK(config.remote_keys() == std::set<std::string_view>{"bitrate_bps"});
	CHECK(config.bitrate_bps == 60'000'000);
	CHECK(config.resolution_scale == 0.8f);
	CHECK(config.codec == wivrn::video_codec::av1);
	CHECK(saved(config) == headset_file);

	// clear
	config.apply_remote(every_key());
	config.clear_remote();
	CHECK(config.remote_keys().empty());
	check_headset_values(config);
	CHECK(saved(config) == headset_file);
	config.clear_remote();
	check_headset_values(config);

	// a change made on the headset afterwards is saved
	config.bitrate_bps = 40'000'000;
	CHECK(saved(config).find("\"bitrate_bps\":40000000") != std::string::npos);

	// a feature the headset never stored is not left on
	configuration fresh(system, session);
	fresh.apply_remote({.microphone = true});
	CHECK(fresh.check_feature(feature::microphone));
	CHECK(saved(fresh).find("\"microphone\":false") != std::string::npos);
	fresh.clear_remote();
	CHECK(not fresh.check_feature(feature::microphone));

	std::printf("%d checks, %d failures\n", checks, failures);
	return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
