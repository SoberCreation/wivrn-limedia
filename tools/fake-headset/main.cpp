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

// A stand-in headset for tests: it connects to a server of the same commit, as
// a headset would, and logs what the server sends. See docs/fake-headset.md.

#include "application.h"
#include "wivrn_client.h"

#include <CLI/CLI.hpp>
#include <boost/pfr/tuple_size.hpp>
#include <magic_enum.hpp>

#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <netdb.h>

#include <sys/stat.h>

using namespace std::chrono_literals;

std::string application::hmd_traits::model_name() const
{
	return "Fake PICO 4";
}

application::hmd_traits application::get_hmd_traits()
{
	return {};
}

namespace
{
volatile std::sig_atomic_t interrupted = 0;
const auto start = std::chrono::steady_clock::now();

template <typename... Args>
void log(std::format_string<Args...> fmt, Args &&... args)
{
	std::chrono::duration<double> t = std::chrono::steady_clock::now() - start;
	std::cout << std::format("{:8.3f} ", t.count()) << std::format(fmt, std::forward<Args>(args)...) << std::endl;
}

template <typename T>
std::string name(T value)
{
	auto s = magic_enum::enum_name(value);
	return s.empty() ? std::to_string(int(value)) : std::string(s);
}

XrTime now_ns()
{
	timespec ts{};
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1'000'000'000 + ts.tv_nsec;
}

template <typename Range, typename F>
std::string join(const Range & range, F && f)
{
	std::string out;
	for (const auto & item: range)
	{
		if (not out.empty())
			out += ',';
		out += f(item);
	}
	return out;
}

std::string describe(const to_headset::settings_push & p)
{
	// A new field of settings_push must be added below
	static_assert(boost::pfr::tuple_size_v<to_headset::settings_push> == 23);

	std::string out;
	auto add = [&](const char * key, const auto & value) {
		if (value)
			out += std::format(" {}={}", key, *value);
	};

	add("bitrate_bps", p.bitrate_bps);
	add("preferred_refresh_rate", p.preferred_refresh_rate);
	add("minimum_refresh_rate", p.minimum_refresh_rate);
	add("fps_divider", p.fps_divider);
	add("foveation_strength", p.foveation_strength);
	add("body_parts", p.body_parts);
	add("resolution_scale", p.resolution_scale);
	if (p.codec)
		out += std::format(" codec={}", p.codec->codec ? name(*p.codec->codec) : "auto");
	add("bit_depth", p.bit_depth);
	add("forward_keyboard", p.forward_keyboard);
	add("forward_mouse", p.forward_mouse);
	add("forward_gamepad", p.forward_gamepad);
	add("foveation_override", p.foveation_override);
	add("foveation_pitch", p.foveation_pitch);
	add("foveation_distance", p.foveation_distance);
	add("supersampling", p.supersampling);
	add("sharpening", p.sharpening);
	add("high_power_mode", p.high_power_mode);
	add("microphone", p.microphone);
	add("hand_tracking", p.hand_tracking);
	add("eye_gaze", p.eye_gaze);
	add("face_tracking", p.face_tracking);
	add("body_tracking", p.body_tracking);

	return out.empty() ? " (no values, the headset decides everything)" : out;
}

struct logger
{
	wivrn_session & session;

	uint64_t video_packets = 0;
	uint64_t video_bytes = 0;
	uint64_t video_frames = 0;
	std::array<uint64_t, 3> last_frame{};
	uint64_t audio_packets = 0;
	float refresh_rate;

	void log_counts()
	{
		log("counts video_stream_data_shard={} video_bytes={} video_frames={} audio_data={}", video_packets, video_bytes, video_frames, audio_packets);
	}

	void operator()(to_headset::crypto_handshake && p)
	{
		log("crypto_handshake state={}", name(p.state));
	}
	void operator()(to_headset::pin_check_2 &&)
	{
		log("pin_check_2");
	}
	void operator()(to_headset::pin_check_4 &&)
	{
		log("pin_check_4");
	}
	void operator()(to_headset::handshake && p)
	{
		log("handshake stream_port={}", p.stream_port);
	}
	void operator()(to_headset::server_message && p)
	{
		log("server_message kind={} msg=\"{}\"", name(p.kind), p.msg);
	}
	void operator()(to_headset::audio_stream_description && p)
	{
		auto device = [](const auto & d) {
			return d ? std::format("{}ch/{}Hz", d->num_channels, d->sample_rate) : std::string("none");
		};
		log("audio_stream_description speaker={} microphone={}", device(p.speaker), device(p.microphone));
	}
	void operator()(to_headset::video_stream_description && p)
	{
		log("video_stream_description width={} height={} codec={} frame_rate={} refresh_rate={}",
		    p.width,
		    p.height,
		    join(p.codec, [](video_codec c) { return name(c); }),
		    p.frame_rate,
		    p.refresh_rate);
		if (p.refresh_rate > 0)
			refresh_rate = p.refresh_rate;
	}
	void operator()(audio_data &&)
	{
		if (audio_packets++ == 0)
			log("audio_data (first one, the rest are only counted)");
	}
	// Video is never decoded, the packets are counted and dropped
	void operator()(to_headset::video_stream_data_shard && p)
	{
		if (video_packets++ == 0)
			log("video_stream_data_shard (first one, the rest are only counted) stream={} frame={} shard={} bytes={}", p.stream_item_idx, p.frame_idx, p.shard_idx, p.payload.size());
		video_bytes += p.payload.size();
		if (p.stream_item_idx < last_frame.size() and last_frame[p.stream_item_idx] != p.frame_idx + 1)
		{
			last_frame[p.stream_item_idx] = p.frame_idx + 1;
			++video_frames;
		}
	}
	void operator()(to_headset::haptics && p)
	{
		log("haptics id={} duration_ns={} frequency={} amplitude={}", name(p.id), p.duration.count(), p.frequency, p.amplitude);
	}
	void operator()(to_headset::timesync_query && p)
	{
		log("timesync_query query={}", p.query);
		session.send_stream(from_headset::timesync_response{.query = p.query, .response = now_ns()});
	}
	void operator()(to_headset::tracking_control && p)
	{
		log("tracking_control samples={} motions_to_photons_ns={}", p.pattern.size(), p.motions_to_photons);
	}
	void operator()(to_headset::feature_control && p)
	{
		log("feature_control feature={} state={}", name(p.f), p.state);
	}
	void operator()(to_headset::refresh_rate_change && p)
	{
		log("refresh_rate_change hz={}", p.hz);
		// A headset reports the change once its display has switched
		float to = p.hz == 0 ? refresh_rate : p.hz;
		session.send_control(from_headset::refresh_rate_changed{.from = refresh_rate, .to = to});
		refresh_rate = to;
	}
	void operator()(to_headset::stream_tab_change && p)
	{
		log("stream_tab_change tab={}", name(p.tab));
	}
	void operator()(to_headset::application_list && p)
	{
		log("application_list applications={} language={} country={}", p.applications.size(), p.language, p.country);
	}
	void operator()(to_headset::application_icon && p)
	{
		log("application_icon id={} bytes={}", p.id, p.image.size());
	}
	void operator()(to_headset::running_applications && p)
	{
		log("running_applications applications={} names={}", p.applications.size(), join(p.applications, [](const auto & a) { return a.name; }));
	}
	void operator()(to_headset::settings_push && p)
	{
		log("settings_push{}", describe(p));
	}
};

template <typename T>
T parse_number(std::string_view text)
{
	T value{};
	auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
	if (error != std::errc{} or end != text.data() + text.size())
		throw std::runtime_error(std::format("not a number: \"{}\"", text));
	return value;
}

void apply_setting(from_headset::settings_changed & s, const std::string & argument)
{
	auto eq = argument.find('=');
	if (eq == std::string::npos)
		throw std::runtime_error("expected key=value, got " + argument);
	auto key = argument.substr(0, eq);
	auto value = argument.substr(eq + 1);

	if (key == "preferred_refresh_rate")
		s.preferred_refresh_rate = parse_number<float>(value);
	else if (key == "minimum_refresh_rate")
		s.minimum_refresh_rate = parse_number<float>(value);
	else if (key == "fps_divider")
		s.fps_divider = parse_number<uint32_t>(value);
	else if (key == "bitrate_bps")
		s.bitrate_bps = parse_number<uint32_t>(value);
	else if (key == "mirror_gamepad" and (value == "true" or value == "false"))
		s.mirror_gamepad = value == "true";
	else if (key == "enabled_body_parts")
		s.enabled_body_parts = parse_number<uint32_t>(value);
	else
		throw std::runtime_error("unknown setting or bad value: " + argument);
}

crypto::key load_key(const std::filesystem::path & path)
{
	if (std::filesystem::exists(path))
	{
		std::ifstream file{path};
		return crypto::key::from_private_key(std::string{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()});
	}

	auto key = crypto::key::generate_x448_keypair();
	// The private key is only for this user
	auto mask = umask(0077);
	std::ofstream file{path};
	file << key.private_key();
	file.close();
	umask(mask);
	if (not file)
		throw std::runtime_error("cannot write " + path.string());
	log("new key written to {}", path.string());
	return key;
}

std::unique_ptr<wivrn_session> connect(const std::string & host, int port, bool tcp_only, crypto::key & key, const std::string & pin)
{
	addrinfo hints{.ai_socktype = SOCK_STREAM};
	addrinfo * result = nullptr;
	if (int error = getaddrinfo(host.c_str(), std::to_string(port).c_str(), &hints, &result))
		throw std::runtime_error(std::format("cannot resolve {}: {}", host, gai_strerror(error)));
	std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> holder{result, &freeaddrinfo};

	auto pin_enter = [&](int) {
		if (pin.empty())
			throw std::runtime_error("this key is not paired with the server, run again with --pin");
		return pin;
	};

	if (result->ai_family == AF_INET)
		return std::make_unique<wivrn_session>(*reinterpret_cast<sockaddr_in *>(result->ai_addr), tcp_only, key, pin_enter);
	return std::make_unique<wivrn_session>(*reinterpret_cast<sockaddr_in6 *>(result->ai_addr), tcp_only, key, pin_enter);
}

struct options
{
	std::string host = "127.0.0.1";
	int port = 9757;
	bool tcp_only = false;
	std::string key;
	std::string pin;
	double duration = 5;
	std::vector<std::string> settings;

	// PICO 4
	std::vector<uint16_t> panel = {2160, 2160};
	double resolution_scale = 1.2;
	double stream_scale = 0.5;
	std::vector<float> refresh_rates = {72, 90};
	float preferred_refresh_rate = 90;
	uint32_t bitrate = 50'000'000;
	std::vector<std::string> codecs = {"h265", "h264"};
	std::string system_name = "PICO 4";
	bool audio = false;
};

from_headset::headset_info_packet make_info(const options & o)
{
	from_headset::headset_info_packet info{
	        .render_eye_width = uint16_t(o.panel[0] * o.resolution_scale),
	        .render_eye_height = uint16_t(o.panel[1] * o.resolution_scale),
	        .available_refresh_rates = o.refresh_rates,
	        .settings = {
	                .preferred_refresh_rate = o.preferred_refresh_rate,
	                .bitrate_bps = o.bitrate,
	        },
	        .hand_tracking = true,
	        .palm_pose = true,
	        .user_presence = true,
	        .passthrough = true,
	        .system_name = o.system_name,
	        .language = "en",
	        .country = "US",
	};
	info.stream_eye_width = info.render_eye_width * o.stream_scale;
	info.stream_eye_height = info.render_eye_height * o.stream_scale;

	// Without audio the server creates no sound device on the PC
	if (o.audio)
	{
		info.speaker = {.num_channels = 2, .sample_rate = 48000};
		info.microphone = {.num_channels = 1, .sample_rate = 48000};
	}

	for (const auto & codec: o.codecs)
	{
		auto value = magic_enum::enum_cast<video_codec>(codec);
		if (not value)
			throw std::runtime_error("unknown codec " + codec);
		info.supported_codecs.push_back({.codec = *value, .supports_10bit = *value == h265 or *value == av1});
	}

	return info;
}

void run(const options & o)
{
	// Read the arguments before anything reaches the server
	const auto info = make_info(o);
	auto changed = info.settings;
	for (const auto & setting: o.settings)
		apply_setting(changed, setting);

	auto key = load_key(o.key);

	log("connecting to {} port {}", o.host, o.port);
	auto session = connect(o.host, o.port, o.tcp_only, key, o.pin);
	log("handshake finished");

	logger visitor{.session = *session, .refresh_rate = o.preferred_refresh_rate};

	session->send_control(from_headset::headset_info_packet{info});
	log("sent headset_info_packet render={}x{} stream={}x{} refresh_rates={} preferred={} bitrate_bps={} codecs={} system_name=\"{}\" audio={}",
	    info.render_eye_width,
	    info.render_eye_height,
	    info.stream_eye_width,
	    info.stream_eye_height,
	    join(info.available_refresh_rates, [](float f) { return std::format("{}", f); }),
	    info.settings.preferred_refresh_rate,
	    info.settings.bitrate_bps,
	    join(info.supported_codecs, [](const auto & c) { return name(c.codec); }),
	    info.system_name,
	    o.audio);
	session->send_control(from_headset::session_state_changed{.state = XR_SESSION_STATE_FOCUSED});
	session->send_control(from_headset::stream_tab_changed{.tab = stream_tab::hidden});

	const auto begin = std::chrono::steady_clock::now();
	const auto end = begin + std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(o.duration));
	auto next_counts = begin + 5s;
	bool send_settings = not o.settings.empty();

	while (not interrupted)
	{
		auto now = std::chrono::steady_clock::now();
		if (o.duration > 0 and now >= end)
			break;

		if (send_settings and now >= begin + 1s)
		{
			session->send_control(from_headset::settings_changed{changed});
			log("sent settings_changed preferred_refresh_rate={} minimum_refresh_rate={} fps_divider={} bitrate_bps={} mirror_gamepad={} enabled_body_parts={}",
			    changed.preferred_refresh_rate,
			    changed.minimum_refresh_rate,
			    changed.fps_divider,
			    changed.bitrate_bps,
			    changed.mirror_gamepad,
			    changed.enabled_body_parts);
			send_settings = false;
		}

		if (now >= next_counts)
		{
			if (visitor.video_packets or visitor.audio_packets)
				visitor.log_counts();
			next_counts += 5s;
		}

		try
		{
			session->poll(visitor, 100ms);
		}
		catch (std::system_error & e)
		{
			// A signal interrupts the wait
			if (e.code().value() != EINTR)
				throw;
		}
	}

	visitor.log_counts();
	log("done, received {} bytes, sent {} bytes", session->bytes_received(), session->bytes_sent());
	if (send_settings)
		throw std::runtime_error("ran for less than 1 s, settings_changed was not sent");
}
} // namespace

int main(int argc, char ** argv)
{
	options o;

	CLI::App app{"Stand-in headset for testing a wivrn-limedia server"};
	app.add_option("--server", o.host, "Server address")->capture_default_str();
	app.add_option("--port", o.port, "Server port")->capture_default_str();
	app.add_flag("--tcp-only", o.tcp_only, "Do not use the UDP stream socket");
	app.add_option("--key", o.key, "File with the headset's private key, created if missing")->required();
	app.add_option("--pin", o.pin, "PIN from \"wivrnctl pair\", needed for the first run of a key");
	app.add_option("--duration", o.duration, "Seconds to stay connected, 0 until interrupted")->capture_default_str();
	app.add_option("--send-settings-changed", o.settings, "key=value, sent once as settings_changed after 1 s; keys: preferred_refresh_rate, minimum_refresh_rate, fps_divider, bitrate_bps, mirror_gamepad, enabled_body_parts");
	app.add_option("--panel", o.panel, "Panel width and height per eye")->expected(2)->capture_default_str();
	app.add_option("--resolution-scale", o.resolution_scale, "Render size relative to the panel")->capture_default_str();
	app.add_option("--stream-scale", o.stream_scale, "Stream size relative to the render size")->capture_default_str();
	app.add_option("--refresh-rates", o.refresh_rates, "Available refresh rates")->delimiter(',')->capture_default_str();
	app.add_option("--preferred-refresh-rate", o.preferred_refresh_rate, "0 for automatic")->capture_default_str();
	app.add_option("--bitrate", o.bitrate, "Bitrate in bit/s")->capture_default_str();
	app.add_option("--codecs", o.codecs, "Codecs, preferred first: h264, h265, av1, raw")->delimiter(',')->capture_default_str();
	app.add_option("--system-name", o.system_name, "OpenXR system name")->capture_default_str();
	app.add_flag("--audio", o.audio, "Report a speaker and a microphone, the server then creates sound devices");
	CLI11_PARSE(app, argc, argv);

	std::signal(SIGPIPE, SIG_IGN);
	struct sigaction action{};
	action.sa_handler = [](int) { interrupted = 1; };
	sigaction(SIGINT, &action, nullptr);
	sigaction(SIGTERM, &action, nullptr);

	try
	{
		run(o);
		return 0;
	}
	catch (std::exception & e)
	{
		log("error: {}", e.what());
		return 1;
	}
}
