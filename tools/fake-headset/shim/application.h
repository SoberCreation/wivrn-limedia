// Replacement for client/application.h: the only thing client/wivrn_client.cpp
// takes from it is the headset's model name, sent when connecting.

#pragma once

#include <string>

namespace application
{
struct hmd_traits
{
	std::string model_name() const;
};

hmd_traits get_hmd_traits();
} // namespace application
