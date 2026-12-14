/*
 * WiVRn VR streaming
 * Copyright (C) 2024  Guillaume Meunier <guillaume.meunier@centraliens.net>
 * Copyright (C) 2024  Patrick Nicolas <patricknicolas@laposte.net>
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

#include "configuration.h"
#include "application.h"
#include "utils/contains.h"
#include "utils/json_string.h"
#include "wivrn_packets.h"

#include <fstream>
#include <functional>
#include <magic_enum.hpp>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

#ifdef __ANDROID__
#include "android/permissions.h"
#endif

// If no refresh rate is configured, don't select a too high one
static const float max_default_rate = 100;

// key <-> member serialization descriptor for scalar settings (see config_fields()).
// The few settings that aren't scalars are handled explicitly in save()/load().
struct config_field
{
	std::function<void(std::ostream &, const configuration &)> save;
	std::function<void(simdjson::dom::element, configuration &)> load;
};

namespace
{
template <typename>
inline constexpr bool is_optional_v = false;
template <typename T>
inline constexpr bool is_optional_v<std::optional<T>> = true;

template <typename T>
struct remove_optional
{
	using type = T;
};
template <typename T>
struct remove_optional<std::optional<T>>
{
	using type = T;
};

std::ostream & operator<<(std::ostream & stream, feature f)
{
	return stream << "\"" << magic_enum::enum_name(f) << "\"";
}

template <typename T>
void write_value(std::ostream & json, const T & value)
{
	if constexpr (std::is_same_v<T, bool>)
		json << std::boolalpha << value;
	else if constexpr (std::is_same_v<T, std::string>)
		json << json_string(value);
	else if constexpr (std::is_enum_v<T>)
		json << json_string(magic_enum::enum_name(value));
	else if constexpr (std::is_integral_v<T>)
		json << (uint64_t)value;
	else // floating point
		json << value;
}

template <typename T>
std::optional<T> read_value(simdjson::simdjson_result<simdjson::dom::element> val)
{
	if constexpr (std::is_same_v<T, bool>)
	{
		if (val.is_bool())
			return val.get_bool();
	}
	else if constexpr (std::is_same_v<T, std::string>)
	{
		if (val.is_string())
			return std::string(std::string_view(val.get_string().value()));
	}
	else if constexpr (std::is_enum_v<T>)
	{
		if (val.is_string())
		{
			auto name = val.get_string().value();
			for (const auto & [e, n]: magic_enum::enum_entries<T>())
				if (name == n)
					return e;
		}
	}
	else if constexpr (std::is_integral_v<T>)
	{
		if (val.is_uint64())
			return (T)val.get_uint64();
		if (val.is_int64() and int64_t(val.get_int64()) >= 0)
			return (T)val.get_int64();
	}
	else // floating point
	{
		if (val.is_double())
			return (T)val.get_double();
		if (val.is_int64())
			return (T)val.get_int64();
		if (val.is_uint64())
			return (T)val.get_uint64();
	}
	return std::nullopt;
}

// build a field for a plain member: bool / float / integral / std::string / enum,
// optionally wrapped in std::optional (only written when set).
// For a setting the PC can own, headset_value is where the headset's own value is kept.
template <typename T>
config_field scalar(const char * key, T configuration::* member, std::optional<T> configuration::* headset_value = nullptr)
{
	return {
	        .save = [key, member, headset_value](std::ostream & json, const configuration & c) {
		        const T & value = headset_value and c.*headset_value ? *(c.*headset_value) : c.*member;
		        if constexpr (is_optional_v<T>)
		        {
			        if (value)
			        {
				        json << ",\"" << key << "\":";
				        write_value(json, *value);
			        }
		        }
		        else
		        {
			        json << ",\"" << key << "\":";
			        write_value(json, value);
		        } },
	        .load = [key, member](simdjson::dom::element root, configuration & c) {
		        if (auto v = read_value<typename remove_optional<T>::type>(root[key]))
			        c.*member = *v; },
	};
}

// Write the PC's value, keeping the headset's own one the first time.
// Without a PC value, give the headset's own value back.
template <typename T>
void override_setting(std::set<std::string_view> & owned_keys,
                      std::string_view key,
                      T & value,
                      std::optional<T> & headset_value,
                      const std::optional<T> & pc_value)
{
	if (pc_value)
	{
		if (not headset_value)
			headset_value = value;
		value = *pc_value;
		owned_keys.insert(key);
	}
	else if (headset_value)
	{
		value = *headset_value;
		headset_value.reset();
		owned_keys.erase(key);
	}
}
} // namespace

bool configuration::check_feature(feature f) const
{
	{
		std::lock_guard lock(mutex);

		auto & system = application::get_system();

		auto it = features.find(f);
		if (it == features.end())
			return false;

		// Skip permission checks if not requested
		if (not it->second)
			return false;
		switch (f)
		{
			case feature::microphone:
				break;
			case feature::hand_tracking:
				if (not system.hand_tracking_supported())
					return false;
				break;
			case feature::eye_gaze:
				if (not application::get_eye_gaze_supported())
					return false;
				break;
			case feature::face_tracking:
				if (system.face_tracker_supported() == xr::face_tracker_type::none)
					return false;
				break;
			case feature::body_tracking:
				if (system.body_tracker_supported() == xr::body_tracker_type::none)
					return false;
				break;
		}
	}
#ifdef __ANDROID__
	return check_permission(application::get_hmd_traits().permission_name(f));
#else
	return true;
#endif
}

void configuration::set_feature(feature f, bool state)
{
#ifdef __ANDROID__
	if (state)
	{
		request_permission(application::get_hmd_traits().permission_name(f), [this, f](bool granted) {
			{
				std::lock_guard lock(mutex);
				features[f] = granted;
			}
			save();
		});

		return;
	}
#endif
	{
		std::lock_guard lock(mutex);
		features[f] = state;
	}
	save();
}

configuration::configuration(xr::system & system, xr::session & session)
{
	passthrough_enabled = system.passthrough_supported() == xr::passthrough_type::color;
	features[feature::hand_tracking] = system.hand_tracking_supported();

	const auto & rates = session.get_refresh_rates();
	preferred_refresh_rate = rates.empty() ? 0 : rates[0];
	for (auto rate: rates)
	{
		if (rate >= max_default_rate)
			break;
		preferred_refresh_rate = rate;
	}
}

configuration::configuration(xr::system & system, xr::session & session, const std::filesystem::path & config_path) :
        configuration(system, session)
{
	try
	{
		simdjson::dom::parser parser;
		simdjson::dom::element root = parser.load(config_path.native());
		for (simdjson::dom::object i: simdjson::dom::array(root["servers"]))
		{
			server_data data{
			        .autoconnect = i["autoconnect"].get_bool(),
			        .manual = i["manual"].get_bool(),
			        .visible = false,
			        .compatible = true,
			        .service = {
			                .name = (std::string)i["pretty_name"],
			                .hostname = (std::string)i["hostname"],
			                .port = (int)i["port"].get_int64(),
			                .tcp_only = i["tcp_only"].is_bool() && i["tcp_only"].get_bool(),
			                .txt = {{"cookie", (std::string)i["cookie"]}}

			        }};
			servers.emplace(data.service.txt["cookie"], data);
		}

		float default_refresh_rate = preferred_refresh_rate;

		for (const auto & f: config_fields())
			f.load(root, *this);

		// refresh rate must be supported by this headset, otherwise fall back to the default
		const auto & rates = session.get_refresh_rates();
		if (preferred_refresh_rate != 0 and not utils::contains(rates, preferred_refresh_rate))
			preferred_refresh_rate = default_refresh_rate;

		if (auto val = root["body_parts"]; val.is_object())
		{
			for (const auto & [b, name]: magic_enum::enum_entries<wivrn::from_headset::body_part_mask>())
			{
				const auto & body_part = val[name];
				if (!body_part.is_bool())
					continue;

				if (body_part.get_bool())
				{
					body_part_mask |= std::to_underlying(b);
				}
				else
				{
					body_part_mask &= ~std::to_underlying(b);
				}
			}
		}

		// nested object
		if (auto val = root["openxr_post_processing"]; val.is_object())
		{
			auto obj = val.get_object();
			openxr_post_processing = {};
			if (auto v = obj["super_sampling"]; v.is_int64())
				openxr_post_processing.super_sampling = v.get_int64();
			if (auto v = obj["sharpening"]; v.is_int64())
				openxr_post_processing.sharpening = v.get_int64();
		}

		// feature flags, keyed by enum name
		for (const auto & [f, name]: magic_enum::enum_entries<feature>())
			if (auto val = root[name]; val.is_bool())
				features[f] = val.get_bool();

		if (system.passthrough_supported() == xr::passthrough_type::none)
			passthrough_enabled = false;
	}
	catch (std::exception & e)
	{
		spdlog::warn("Cannot read configuration: {}", e.what());
	}
}

const std::vector<config_field> & configuration::config_fields()
{
	static const std::vector<config_field> fields = {
	        scalar("resolution_scale", &configuration::resolution_scale, &configuration::own_resolution_scale),
	        scalar("bitrate_bps", &configuration::bitrate_bps, &configuration::own_bitrate_bps),
	        scalar("enable_stream_gui", &configuration::enable_stream_gui),
	        scalar("app_list_view", &configuration::app_list_view),
	        scalar("app_icon_size", &configuration::app_icon_size),
	        scalar("theme_preset", &configuration::theme_preset),
	        scalar("theme_accent", &configuration::theme_accent),
	        scalar("theme_rounding", &configuration::theme_rounding),
	        scalar("theme_card_rounding", &configuration::theme_card_rounding),
	        scalar("theme_font_scale", &configuration::theme_font_scale),
	        scalar("theme_background_alpha", &configuration::theme_background_alpha),
	        scalar("passthrough_enabled", &configuration::passthrough_enabled),
	        scalar("passthrough_boundary_enabled", &configuration::passthrough_boundary_enabled),
	        scalar("mic_unprocessed_audio", &configuration::mic_unprocessed_audio),
	        scalar("forward_keyboard", &configuration::forward_keyboard, &configuration::own_forward_keyboard),
	        scalar("forward_mouse", &configuration::forward_mouse, &configuration::own_forward_mouse),
	        scalar("forward_gamepad", &configuration::forward_gamepad, &configuration::own_forward_gamepad),
	        scalar("emulated_gamepad", &configuration::emulated_gamepad),
	        scalar("virtual_keyboard_layout", &configuration::virtual_keyboard_layout),
	        scalar("override_foveation_enable", &configuration::override_foveation_enable, &configuration::own_override_foveation_enable),
	        scalar("override_foveation_pitch", &configuration::override_foveation_pitch, &configuration::own_override_foveation_pitch),
	        scalar("override_foveation_distance", &configuration::override_foveation_distance, &configuration::own_override_foveation_distance),
	        scalar("first_run", &configuration::first_run),
	        scalar("locale", &configuration::locale),
	        scalar("environment_model", &configuration::environment_model),
	        scalar("high_power_mode", &configuration::high_power_mode, &configuration::own_high_power_mode),
	        scalar("fps_divider", &configuration::fps_divider, &configuration::own_fps_divider),
	        scalar("extended_config", &configuration::extended_config),
	        scalar("preferred_refresh_rate", &configuration::preferred_refresh_rate, &configuration::own_preferred_refresh_rate),
	        scalar("minimum_refresh_rate", &configuration::minimum_refresh_rate, &configuration::own_minimum_refresh_rate),
	        scalar("stream_scale", &configuration::stream_scale, &configuration::own_stream_scale),
	        scalar("codec", &configuration::codec, &configuration::own_codec),
	        scalar("bit_depth", &configuration::bit_depth, &configuration::own_bit_depth),
	        scalar("usb_network", &configuration::usb_network),
	        scalar("height_offset_standing", &configuration::height_offset_standing),
	        scalar("height_offset_seated", &configuration::height_offset_seated),
	        scalar("default_posture", &configuration::default_posture),
	};
	return fields;
}

void configuration::save()
{
	std::lock_guard lock(mutex);

	std::stringstream ss;

	for (auto & [cookie, server_data]: servers)
	{
		if (server_data.autoconnect or server_data.manual)
		{
			ss << "{";
			ss << "\"autoconnect\":" << std::boolalpha << server_data.autoconnect << ",";
			ss << "\"manual\":" << std::boolalpha << server_data.manual << ",";
			ss << "\"pretty_name\":" << json_string(server_data.service.name) << ",";
			ss << "\"hostname\":" << json_string(server_data.service.hostname) << ",";
			ss << "\"port\":" << server_data.service.port << ",";
			ss << "\"tcp_only\":" << std::boolalpha << server_data.service.tcp_only << ",";
			ss << "\"cookie\":" << json_string(cookie);
			ss << "},";
		}
	}

	std::string servers_str = ss.str();
	if (servers_str != "")
		servers_str.pop_back(); // Remove last comma

	std::ofstream json(application::get_config_path() / "client.json");

	json << "{\"servers\":[" << servers_str << "]";

	for (const auto & f: config_fields())
		f.save(json, *this);

	// nested object
	json << ",\"openxr_post_processing\":{\"super_sampling\":" << own_super_sampling.value_or(openxr_post_processing.super_sampling);
	json << ",\"sharpening\":" << own_sharpening.value_or(openxr_post_processing.sharpening) << "}";

	{
		const auto mask = own_body_part_mask.value_or(body_part_mask);
		bool first = true;
		json << ",\"body_parts\": {";
		for (const auto & [b, name]: magic_enum::enum_entries<wivrn::from_headset::body_part_mask>())
		{
			if (not first)
				json << ",";
			first = false;
			json << '"' << name << "\":" << std::boolalpha << bool(mask & std::to_underlying(b));
		}
		json << "}";
	}

	// feature flags, keyed by enum name
	for (auto & [key, value]: features)
	{
		auto it = own_features.find(key);
		const bool headset_value = it == own_features.end() ? value : it->second.value_or(value);
		json << "," << key << ":" << std::boolalpha << headset_value;
	}

	json << "}";
}

void configuration::apply_remote(const wivrn::to_headset::settings_push & push)
{
	std::lock_guard lock(mutex);

	auto apply = [this](std::string_view key, auto & value, auto & headset_value, const auto & pc_value) {
		using T = std::remove_reference_t<decltype(value)>;
		std::optional<T> converted;
		if (pc_value)
			converted.emplace(*pc_value);
		override_setting(owned_keys, key, value, headset_value, converted);
	};

	apply("bitrate_bps", bitrate_bps, own_bitrate_bps, push.bitrate_bps);
	apply("preferred_refresh_rate", preferred_refresh_rate, own_preferred_refresh_rate, push.preferred_refresh_rate);
	apply("fps_divider", fps_divider, own_fps_divider, push.fps_divider);
	apply("body_parts", body_part_mask, own_body_part_mask, push.body_parts);
	apply("resolution_scale", resolution_scale, own_resolution_scale, push.resolution_scale);
	apply("bit_depth", bit_depth, own_bit_depth, push.bit_depth);
	apply("forward_keyboard", forward_keyboard, own_forward_keyboard, push.forward_keyboard);
	apply("forward_mouse", forward_mouse, own_forward_mouse, push.forward_mouse);
	apply("forward_gamepad", forward_gamepad, own_forward_gamepad, push.forward_gamepad);
	apply("foveation_override", override_foveation_enable, own_override_foveation_enable, push.foveation_override);
	apply("foveation_pitch", override_foveation_pitch, own_override_foveation_pitch, push.foveation_pitch);
	apply("foveation_distance", override_foveation_distance, own_override_foveation_distance, push.foveation_distance);
	apply("high_power_mode", high_power_mode, own_high_power_mode, push.high_power_mode);

	// 0 means no minimum
	std::optional<std::optional<float>> minimum;
	if (push.minimum_refresh_rate)
	{
		minimum.emplace();
		if (*push.minimum_refresh_rate > 0)
			*minimum = *push.minimum_refresh_rate;
	}
	override_setting(owned_keys, "minimum_refresh_rate", minimum_refresh_rate, own_minimum_refresh_rate, minimum);

	// the strength is 1 minus the ratio of stream size to render size
	std::optional<std::optional<float>> scale;
	if (push.foveation_strength)
		scale.emplace(float(1 - *push.foveation_strength));
	override_setting(owned_keys, "foveation_strength", stream_scale, own_stream_scale, scale);

	// an empty codec means automatic
	std::optional<std::optional<wivrn::video_codec>> chosen_codec;
	if (push.codec)
		chosen_codec.emplace(push.codec->codec);
	override_setting(owned_keys, "codec", codec, own_codec, chosen_codec);

	// 0 off, 1 normal, 2 quality
	auto layer_flag = [](const std::optional<uint32_t> & level, XrCompositionLayerSettingsFlagsFB normal, XrCompositionLayerSettingsFlagsFB quality) {
		std::optional<XrCompositionLayerSettingsFlagsFB> flag;
		if (level)
			flag = *level == 1 ? normal : *level == 2 ? quality
			                                          : 0;
		return flag;
	};
	override_setting(owned_keys,
	                 "supersampling",
	                 openxr_post_processing.super_sampling,
	                 own_super_sampling,
	                 layer_flag(push.supersampling, XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB, XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SUPER_SAMPLING_BIT_FB));
	override_setting(owned_keys,
	                 "sharpening",
	                 openxr_post_processing.sharpening,
	                 own_sharpening,
	                 layer_flag(push.sharpening, XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB, XR_COMPOSITION_LAYER_SETTINGS_QUALITY_SHARPENING_BIT_FB));

	for (auto [f, key, pc_value]: {
	             std::tuple(feature::microphone, "microphone", push.microphone),
	             std::tuple(feature::hand_tracking, "hand_tracking", push.hand_tracking),
	             std::tuple(feature::eye_gaze, "eye_gaze", push.eye_gaze),
	             std::tuple(feature::face_tracking, "face_tracking", push.face_tracking),
	             std::tuple(feature::body_tracking, "body_tracking", push.body_tracking),
	     })
	{
		// don't add an entry for a feature that was never touched
		if (pc_value or own_features[f])
			override_setting(owned_keys, key, features[f], own_features[f], pc_value);
	}
}

void configuration::clear_remote()
{
	apply_remote({});
}

std::set<std::string_view> configuration::remote_keys() const
{
	std::lock_guard lock(mutex);
	return owned_keys;
}

void configuration::set_stream_scale(float val)
{
	stream_scale = val;
}

float configuration::get_stream_scale() const
{
	if (stream_scale)
		return *stream_scale;
	return get_default_stream_scale();
}

float configuration::get_default_stream_scale() const
{
	if (check_feature(feature::eye_gaze))
		return 0.3;
	return 0.5;
}

float configuration::get_height_offset() const
{
	std::lock_guard lock(mutex);
	return default_posture == posture::seated ? height_offset_seated : height_offset_standing;
}

void configuration::set_height_offset(float value)
{
	std::lock_guard lock(mutex);
	(default_posture == posture::seated ? height_offset_seated : height_offset_standing) = value;
}

posture configuration::get_posture() const
{
	std::lock_guard lock(mutex);
	return default_posture;
}

void configuration::set_posture(posture p)
{
	std::lock_guard lock(mutex);
	default_posture = p;
}
