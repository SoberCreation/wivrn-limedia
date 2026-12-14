/*
 * WiVRn VR streaming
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

#include <CLI/CLI.hpp>
#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <ranges>
#include <string_view>
#include <systemd/sd-bus.h>
#include <type_traits>

struct deleter
{
	void operator()(sd_bus * p)
	{
		sd_bus_unref(p);
	}
	void operator()(sd_bus_message * p)
	{
		sd_bus_message_unref(p);
	}
};

struct headset
{
	std::string name;
	std::string public_key;
	std::optional<std::chrono::system_clock::time_point> last_connection;
};

using sd_bus_ptr = std::unique_ptr<sd_bus, deleter>;
using sd_bus_message_ptr = std::unique_ptr<sd_bus_message, deleter>;

const char * destination = "io.github.wivrn.Server";
const char * path = "/io/github/wivrn/Server";
const char * interface = "io.github.wivrn.Server";

struct dbus_error : std::runtime_error
{
	std::string name;

	dbus_error(const std::string & message, const char * name) :
	        std::runtime_error(message), name(name ? name : "") {}
};

sd_bus_ptr get_user_bus()
{
	sd_bus * bus = nullptr;
	int ret = sd_bus_open_user(&bus);
	if (ret < 0)
		throw std::runtime_error(std::string("failed to connect to dbus: ") + strerror(-ret));

	return sd_bus_ptr(bus);
}

template <typename... Args>
sd_bus_message_ptr call_method(const sd_bus_ptr & bus, const char * member, const char * signature, Args &&... args)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message * msg = nullptr;
	int ret = sd_bus_call_method(bus.get(), destination, path, interface, member, &error, &msg, signature, std::forward<Args>(args)...);
	if (ret < 0)
	{
		dbus_error e(std::string("call to ") + member + " failed: " + error.message, error.name);
		sd_bus_error_free(&error);
		throw e;
	}
	return sd_bus_message_ptr(msg);
}

sd_bus_message_ptr get_property(const sd_bus_ptr & bus, const char * member, const char * signature)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message * msg = nullptr;
	int ret = sd_bus_get_property(bus.get(), destination, path, interface, member, &error, &msg, signature);
	if (ret < 0)
	{
		dbus_error e(std::string("read property ") + member + " failed: " + error.message, error.name);
		sd_bus_error_free(&error);
		throw e;
	}
	return sd_bus_message_ptr(msg);
}

std::string get_property_string(const sd_bus_ptr & bus, const char * member)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	char * val;
	int ret = sd_bus_get_property_string(bus.get(), destination, path, interface, member, &error, &val);
	if (ret < 0)
	{
		std::runtime_error e(std::string("read property ") + member + " failed: " + error.message);
		sd_bus_error_free(&error);
		throw e;
	}
	std::string res(val);
	free(val);
	return res;
}

template <typename... Args>
void set_property(const sd_bus_ptr & bus, const char * member, const char * signature, Args &&... args)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	int ret = sd_bus_set_property(bus.get(), destination, path, interface, member, &error, signature, std::forward<Args>(args)...);
	if (ret < 0)
	{
		std::runtime_error e(std::string("read property ") + member + " failed: " + error.message);
		sd_bus_error_free(&error);
		throw e;
	}
}

template <typename Rng, typename value_type = std::remove_cvref_t<decltype(*std::declval<Rng>().begin())>>
void print_table(const std::array<std::string, std::tuple_size_v<value_type>> & header, const Rng & data)
{
	constexpr int Columns = std::tuple_size_v<value_type>;

	std::array<size_t, Columns> column_size{};

	for (auto [size, label]: std::views::zip(column_size, header))
	{
		size = std::max(size, label.size());
	}

	std::vector<std::array<std::string, Columns>> lines;
	for (const auto & line: data)
	{
		std::array<std::string, Columns> & line_str = lines.emplace_back();

		std::apply([&](auto &&... args) {int col = 0; ((line_str[col++] = std::format("{}", args)), ...); }, line);

		for (auto [size, label]: std::views::zip(column_size, line_str))
		{
			size = std::max(size, label.size());
		}
	}

	std::cout << "\033[1m";
	for (auto [size, label]: std::views::zip(column_size, header))
	{
		std::cout << std::left << std::setw(size) << label << " ";
	}
	std::cout << "\033[0m\n";

	for (const auto & line: lines)
	{
		for (auto [size, label]: std::views::zip(column_size, line))
		{
			std::cout << std::left << std::setw(size) << label << " ";
		}
		std::cout << "\n";
	}
}

std::vector<headset> get_keys(const sd_bus_ptr & bus)
{
	auto msg = get_property(bus,
	                        "KnownKeys",
	                        "a(ssx)");

	int ret = sd_bus_message_enter_container(msg.get(), 'a', "(ssx)");
	if (ret < 0)
		throw std::system_error(-ret, std::system_category(), "Failed to get paired headsets");

	std::vector<headset> values;
	while (true)
	{
		char * name;
		char * key;
		int64_t timestamp;
		int ret = sd_bus_message_read(msg.get(), "(ssx)", &name, &key, &timestamp);
		if (ret == 0)
			break;
		if (ret < 0)
			throw std::system_error(-ret, std::system_category(), "Failed to get paired headset details");

		std::optional<std::chrono::system_clock::time_point> last_connection;

		if (timestamp)
			last_connection = std::chrono::system_clock::from_time_t(timestamp);

		values.emplace_back(name, key, last_connection);
	}

	return values;
}

void pair(int duration)
{
	if (duration == 0)
	{
		call_method(get_user_bus(),
		            "DisablePairing",
		            "");
	}
	else
	{
		auto pin_msg = call_method(get_user_bus(),
		                           "EnablePairing",
		                           "i",
		                           duration * 60);

		const char * pin;
		int ret = sd_bus_message_read(pin_msg.get(), "s", &pin);
		if (ret < 0)
			throw std::system_error(-ret, std::system_category(), "Failed to read PIN");

		if (std::string_view(pin) == "")
		{
			std::cout << "Cannot enable pairing while session is active." << pin << std::endl;
			return;
		}

		std::cout << "PIN: " << pin << std::endl;
	}
}

void unpair(size_t headset_id)
{
	auto bus = get_user_bus();
	auto values = get_keys(bus);

	if (headset_id < 1 or headset_id > values.size())
		throw std::runtime_error(std::format("Invalid headset number: {}", headset_id));

	call_method(bus, "RevokeKey", "s", values.at(headset_id - 1).public_key.c_str());
}

void tab(std::string tab_name)
{
	auto bus = get_user_bus();
	if (tab_name.empty())
	{
		auto val = get_property_string(bus, "ClientTab");
		if (val.empty())
			std::cout << "<No tab>" << std::endl;
		else
			std::cout << val << std::endl;
	}
	else
	{
		call_method(bus, "SetClientTab", "s", tab_name.c_str());
	}
}

template <typename T, typename U>
auto member(T U::* x)
{
	return std::views::transform([x](const auto & y) { return y.*x; });
}

std::string relative_timestamp(std::optional<std::chrono::system_clock::time_point> t)
{
	static const auto now = std::chrono::system_clock::now();

	if (!t)
		return "Unknown";

	auto how_long_ago = std::chrono::duration_cast<std::chrono::seconds>(now - *t).count();

	if (how_long_ago < 0)
		return std::format("{}", *t);

	if (how_long_ago < 2 * 60)
		return std::format("{} seconds ago", how_long_ago);

	if (how_long_ago < 2 * 3600)
		return std::format("{:.0f} minutes ago", how_long_ago / 60.);

	if (how_long_ago < 2 * 86400)
		return std::format("{:.0f} hours ago", how_long_ago / 3600.);

	return std::format("{:.0f} days ago", how_long_ago / 86400.);
}

void list_paired(bool show_keys)
{
	auto values = get_keys(get_user_bus());

	if (values.empty())
	{
		std::cout << "No paired headset" << std::endl;
	}
	else
	{
		if (show_keys)
			print_table({"", "Headset name", "Last connection", "Public key"},
			            std::views::zip(std::views::iota(1),
			                            values | member(&headset::name),
			                            values | std::views::transform([](const headset & h) { return relative_timestamp(h.last_connection); }),
			                            values | member(&headset::public_key)));
		else
			print_table({"", "Headset name", "Last connection"},
			            std::views::zip(std::views::iota(1),
			                            values | member(&headset::name),
			                            values | std::views::transform([](const headset & h) { return relative_timestamp(h.last_connection); })));
	}
}

void rename(size_t headset_id, const std::string & headset_name)
{
	auto bus = get_user_bus();
	auto values = get_keys(bus);

	if (headset_id < 1 or headset_id > values.size())
		throw std::runtime_error(std::format("Invalid headset number: {}", headset_id));

	call_method(bus, "RenameKey", "ss", values.at(headset_id - 1).public_key.c_str(), headset_name.c_str());
}

void stop_server()
{
	call_method(get_user_bus(), "Quit", "");
}

void disconnect()
{
	call_method(get_user_bus(), "Disconnect", "");
}

// PC settings, see docs/pc-settings.md
struct setting_key
{
	std::string_view name;
	char type;
};

constexpr setting_key setting_keys[] = {
        {"bitrate_bps", 'u'},
        {"preferred_refresh_rate", 'd'},
        {"minimum_refresh_rate", 'd'},
        {"fps_divider", 'u'},
        {"foveation_strength", 'd'},
        {"body_parts", 'u'},
        {"resolution_scale", 'd'},
        {"codec", 's'},
        {"bit_depth", 'u'},
        {"forward_keyboard", 'b'},
        {"forward_mouse", 'b'},
        {"forward_gamepad", 'b'},
        {"foveation_override", 'b'},
        {"foveation_pitch", 'd'},
        {"foveation_distance", 'd'},
        {"supersampling", 'u'},
        {"sharpening", 'u'},
        {"high_power_mode", 'b'},
        {"microphone", 'b'},
        {"hand_tracking", 'b'},
        {"eye_gaze", 'b'},
        {"face_tracking", 'b'},
        {"body_tracking", 'b'},
};

// Run a PC settings command, replacing the D-Bus errors it can get with plain sentences
template <typename F>
void pc_settings_command(F && command)
{
	try
	{
		command();
	}
	catch (dbus_error & e)
	{
		if (e.name == SD_BUS_ERROR_UNKNOWN_METHOD or e.name == SD_BUS_ERROR_UNKNOWN_PROPERTY or
		    // GDBus reports a missing property as invalid arguments
		    (e.name == SD_BUS_ERROR_INVALID_ARGS and std::string_view(e.what()).starts_with("read property ")))
			throw std::runtime_error("This wivrn-server does not support PC settings, update it to use this command.");
		if (e.name == SD_BUS_ERROR_SERVICE_UNKNOWN or e.name == SD_BUS_ERROR_NAME_HAS_NO_OWNER)
			throw std::runtime_error("wivrn-server is not running.");
		throw;
	}
}

bool get_property_bool(const sd_bus_ptr & bus, const char * member)
{
	auto msg = get_property(bus, member, "b");
	int value;
	int ret = sd_bus_message_read(msg.get(), "b", &value);
	if (ret < 0)
		throw std::system_error(-ret, std::system_category(), std::string("Failed to read ") + member);
	return value;
}

// Read an a{sv} property, with values formatted as "set" accepts them
std::map<std::string, std::string> get_settings(const sd_bus_ptr & bus, const char * member)
{
	auto msg = get_property(bus, member, "a{sv}");

	auto check = [member](int ret) {
		if (ret < 0)
			throw std::system_error(-ret, std::system_category(), std::string("Failed to read ") + member);
		return ret;
	};

	std::map<std::string, std::string> values;
	check(sd_bus_message_enter_container(msg.get(), 'a', "{sv}"));
	while (check(sd_bus_message_enter_container(msg.get(), 'e', "sv")))
	{
		const char * key;
		char type;
		const char * contents;
		check(sd_bus_message_read(msg.get(), "s", &key));
		check(sd_bus_message_peek_type(msg.get(), &type, &contents));
		check(sd_bus_message_enter_container(msg.get(), 'v', contents));

		std::string & value = values[key];
		switch (contents[1] == 0 ? contents[0] : 0) // basic types only
		{
			case 'b': {
				int b;
				check(sd_bus_message_read(msg.get(), "b", &b));
				value = b ? "true" : "false";
				break;
			}
			case 'u': {
				uint32_t u;
				check(sd_bus_message_read(msg.get(), "u", &u));
				value = std::format("{}", u);
				break;
			}
			case 'd': {
				double d;
				check(sd_bus_message_read(msg.get(), "d", &d));
				value = std::format("{}", d);
				break;
			}
			case 's': {
				const char * str;
				check(sd_bus_message_read(msg.get(), "s", &str));
				value = str;
				break;
			}
			default:
				check(sd_bus_message_skip(msg.get(), contents));
				value = "?";
		}

		check(sd_bus_message_exit_container(msg.get()));
		check(sd_bus_message_exit_container(msg.get()));
	}

	return values;
}

void settings()
{
	auto bus = get_user_bus();
	auto pc = get_settings(bus, "PcSettings");
	auto effective = get_settings(bus, "EffectiveSettings");

	std::vector<std::string> keys;
	for (const auto & key: setting_keys)
		keys.emplace_back(key.name);
	// keys from a newer server
	for (const auto * values: {&pc, &effective})
		for (const auto & [key, value]: *values)
			if (std::ranges::find(keys, key) == keys.end())
				keys.push_back(key);

	std::vector<std::array<std::string, 3>> lines;
	for (const auto & key: keys)
	{
		auto value_or_dash = [&key](const std::map<std::string, std::string> & values) {
			auto it = values.find(key);
			return it == values.end() ? std::string("-") : it->second;
		};
		lines.push_back({key, value_or_dash(pc), value_or_dash(effective)});
	}

	print_table({"Key", "PC", "In effect"}, lines);
	std::cout << "\nPC \"-\": the headset decides. In effect \"-\": unknown, or no session is running.\n";
}

void append_setting(sd_bus_message * msg, const setting_key & key, const std::string & value)
{
	auto check = [](int ret) {
		if (ret < 0)
			throw std::system_error(-ret, std::system_category(), "Failed to build D-Bus message");
	};

	auto invalid = [&](const char * expected) {
		return std::runtime_error(std::format("Invalid value for {}: \"{}\", expected {}", key.name, value, expected));
	};

	auto parse = [&](auto & out, const char * expected) {
		auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), out);
		if (error != std::errc{} or end != value.data() + value.size())
			throw invalid(expected);
	};

	const char signature[] = {key.type, 0};
	check(sd_bus_message_open_container(msg, 'e', "sv"));
	check(sd_bus_message_append(msg, "s", std::string(key.name).c_str()));
	check(sd_bus_message_open_container(msg, 'v', signature));
	switch (key.type)
	{
		case 'b': {
			int b;
			if (value == "true" or value == "on" or value == "1")
				b = 1;
			else if (value == "false" or value == "off" or value == "0")
				b = 0;
			else
				throw invalid("true or false");
			check(sd_bus_message_append(msg, "b", b));
			break;
		}
		case 'u': {
			uint32_t u;
			parse(u, "a positive integer");
			check(sd_bus_message_append(msg, "u", u));
			break;
		}
		case 'd': {
			double d;
			parse(d, "a number");
			check(sd_bus_message_append(msg, "d", d));
			break;
		}
		case 's':
			check(sd_bus_message_append(msg, "s", value.c_str()));
			break;
	}
	check(sd_bus_message_close_container(msg));
	check(sd_bus_message_close_container(msg));
}

sd_bus_message_ptr new_method_call(const sd_bus_ptr & bus, const char * member)
{
	sd_bus_message * msg = nullptr;
	int ret = sd_bus_message_new_method_call(bus.get(), &msg, destination, path, interface, member);
	if (ret < 0)
		throw std::system_error(-ret, std::system_category(), "Failed to build D-Bus message");
	return sd_bus_message_ptr(msg);
}

sd_bus_message_ptr send_method_call(const sd_bus_ptr & bus, const sd_bus_message_ptr & request, const char * member)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message * reply = nullptr;
	int ret = sd_bus_call(bus.get(), request.get(), 0, &error, &reply);
	if (ret < 0)
	{
		dbus_error e(std::string("call to ") + member + " failed: " + error.message, error.name);
		sd_bus_error_free(&error);
		throw e;
	}
	return sd_bus_message_ptr(reply);
}

std::string read_key_list(const sd_bus_message_ptr & msg)
{
	auto check = [](int ret) {
		if (ret < 0)
			throw std::system_error(-ret, std::system_category(), "Failed to read D-Bus reply");
		return ret;
	};

	std::string keys;
	const char * key;
	check(sd_bus_message_enter_container(msg.get(), 'a', "s"));
	while (check(sd_bus_message_read(msg.get(), "s", &key)))
		keys += (keys.empty() ? "" : " ") + std::string(key);
	check(sd_bus_message_exit_container(msg.get()));
	return keys;
}

void print_pending_restart(const sd_bus_ptr & bus)
{
	if (get_property_bool(bus, "PendingRestart"))
		std::cout << "A restart of the session is pending, apply it with: wivrnctl restart-session" << std::endl;
}

void set_settings(const std::vector<std::string> & arguments)
{
	if (arguments.size() % 2)
		throw std::runtime_error("Missing value for " + arguments.back());

	auto bus = get_user_bus();
	auto request = new_method_call(bus, "SetSettings");

	auto check = [](int ret) {
		if (ret < 0)
			throw std::system_error(-ret, std::system_category(), "Failed to build D-Bus message");
	};

	std::vector<std::string_view> seen;
	check(sd_bus_message_open_container(request.get(), 'a', "{sv}"));
	for (size_t i = 0; i < arguments.size(); i += 2)
	{
		const auto & name = arguments[i];
		auto key = std::ranges::find(setting_keys, std::string_view(name), &setting_key::name);
		if (key == std::end(setting_keys))
			throw std::runtime_error("Unknown setting: " + name + " (\"wivrnctl settings\" lists them)");
		if (std::ranges::find(seen, key->name) != seen.end())
			throw std::runtime_error("Setting given twice: " + name);
		seen.push_back(key->name);

		append_setting(request.get(), *key, arguments[i + 1]);
	}
	check(sd_bus_message_close_container(request.get()));

	auto reply = send_method_call(bus, request, "SetSettings");
	auto applied_live = read_key_list(reply);
	auto next_session = read_key_list(reply);

	if (not applied_live.empty())
		std::cout << "Applied now: " << applied_live << std::endl;
	if (not next_session.empty())
		std::cout << "Saved for the next session: " << next_session << std::endl;
	print_pending_restart(bus);
}

void reset_settings(const std::vector<std::string> & keys)
{
	auto bus = get_user_bus();
	auto request = new_method_call(bus, "ResetSettings");

	std::vector<char *> strv;
	for (const auto & key: keys)
		strv.push_back(const_cast<char *>(key.c_str()));
	strv.push_back(nullptr);

	int ret = sd_bus_message_append_strv(request.get(), strv.data());
	if (ret < 0)
		throw std::system_error(-ret, std::system_category(), "Failed to build D-Bus message");

	send_method_call(bus, request, "ResetSettings");
	print_pending_restart(bus);
}

bool server_running(const sd_bus_ptr & bus)
{
	sd_bus_error error = SD_BUS_ERROR_NULL;
	sd_bus_message * msg = nullptr;
	int ret = sd_bus_call_method(bus.get(), "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "NameHasOwner", &error, &msg, "s", destination);
	if (ret < 0)
	{
		std::runtime_error e(std::string("call to NameHasOwner failed: ") + error.message);
		sd_bus_error_free(&error);
		throw e;
	}
	sd_bus_message_ptr reply(msg);

	int has_owner;
	ret = sd_bus_message_read(reply.get(), "b", &has_owner);
	if (ret < 0)
		throw std::system_error(-ret, std::system_category(), "Failed to read D-Bus reply");
	return has_owner;
}

void status()
{
	auto bus = get_user_bus();

	bool running = server_running(bus);
	bool headset = false;
	bool session = false;
	bool pending = false;
	if (running)
	{
		// first, so that an unsupported server prints nothing but the error
		pending = get_property_bool(bus, "PendingRestart");
		headset = get_property_bool(bus, "HeadsetConnected");
		session = get_property_bool(bus, "SessionRunning");
	}

	auto yes_no = [](bool b) { return b ? "yes" : "no"; };
	std::cout << "Server running:    " << yes_no(running) << "\n"
	          << "Headset connected: " << yes_no(headset) << "\n"
	          << "Session running:   " << yes_no(session) << "\n"
	          << "Pending restart:   " << yes_no(pending) << std::endl;
}

void restart_session()
{
	call_method(get_user_bus(), "RestartSession", "");
}

int main(int argc, char ** argv)
{
	CLI::App app;

	app.require_subcommand(1);
	app.failure_message(CLI::FailureMessage::help);

	int pairing_duration;
	auto pair_command = app.add_subcommand("pair", "Allow a new headset to connect")
	                            ->callback([&]() { return pair(pairing_duration); });
	pair_command
	        ->add_option("--duration,-d", pairing_duration, "Duration in minutes to allow new connections")
	        ->transform(CLI::Validator([](std::string & input) {
		        if (input.starts_with("-"))
			        throw CLI::ValidationError("duration must be positive");
		        if (input == "unlimited")
			        input = "-1";
		        return "";
	        },
		                           "",
		                           ""))
	        ->default_val(2)
	        ->option_text("INT|unlimited");

	size_t headset_id;
	auto unpair_command = app.add_subcommand("unpair", "Remove a headset")
	                              ->callback([&]() { return unpair(headset_id); });
	unpair_command->add_option("HEADSET", headset_id, "Headset ID from the list-paired subcommand")->required();

	std::string headset_name;
	auto rename_command = app.add_subcommand("rename", "Rename a headset")
	                              ->callback([&]() { return rename(headset_id, headset_name); });
	rename_command->add_option("HEADSET", headset_id, "Headset ID from the list-paired subcommand")->required();
	rename_command->add_option("NAME", headset_name, "New headset name")->required();

	bool show_keys = false;
	auto list_command = app.add_subcommand("list-paired", "List headsets allowed to connect")
	                            ->callback([&]() { list_paired(show_keys); });

	list_command->add_flag("--keys, -k", show_keys, "Show public keys");

	app.add_subcommand("stop-server", "Stop wivrn-server process")
	        ->callback(stop_server);

	app.add_subcommand("disconnect", "Disconnect headset")
	        ->callback(disconnect);

	std::string tab_name;
	app.add_subcommand("tab", "Show or set current tab on headset")
	        ->callback([&]() { return tab(tab_name); })
	        ->add_option("[TAB]", tab_name, "Tab to select");

	app.add_subcommand("settings", "List the settings of the PC and the values in effect")
	        ->callback([]() { pc_settings_command(settings); });

	std::vector<std::string> set_arguments;
	auto set_command = app.add_subcommand("set", "Set stream settings from the PC")
	                           ->callback([&]() { pc_settings_command([&]() { set_settings(set_arguments); }); });
	set_command->add_option("SETTINGS", set_arguments, "KEY VALUE pairs, \"wivrnctl settings\" lists the keys")->required();

	std::vector<std::string> reset_keys;
	auto reset_command = app.add_subcommand("reset", "Let the headset decide settings again")
	                             ->callback([&]() { pc_settings_command([&]() { reset_settings(reset_keys); }); });
	reset_command->add_option("KEY", reset_keys, "Settings to reset, all of them if none is given");

	app.add_subcommand("status", "Show the state of the server")
	        ->callback([]() { pc_settings_command(status); });

	app.add_subcommand("restart-session", "Restart the session to apply pending settings")
	        ->callback([]() { pc_settings_command(restart_session); });

	try
	{
		CLI11_PARSE(app, argc, argv);
	}
	catch (std::exception & e)
	{
		std::cerr << e.what() << std::endl;
		return 1;
	}
}
