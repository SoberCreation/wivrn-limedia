// Replacement for client/utils/i18n.h: no translations in a test program.

#pragma once

#include <string>

#define _(x) std::string(x)
