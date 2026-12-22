#pragma once
#include <string>
#include <string_view>

// SHA-256 for accidental-corruption detection; this is not an authentication MAC.
std::string sha256Hex(std::string_view input);
