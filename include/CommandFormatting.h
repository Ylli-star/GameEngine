#pragma once

#include "Scene.h"
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <string>

// Shared by the Inspector and regression tests. 9 decimal digits are sufficient
// to round-trip any finite IEEE-754 binary32 value via text.
namespace CommandFormatting {
inline std::string quotedName(const std::string& name) {
    std::string text = "\"";
    for (char c : name) {
        if (c == '\\' || c == '"') text += '\\';
        text += c;
    }
    return text + "\"";
}
inline std::string vector(const char* action, const std::string& name, Vec3 v) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(std::numeric_limits<float>::max_digits10)
         << action << ' ' << quotedName(name) << ' ' << v.x << ' ' << v.y << ' ' << v.z;
    return text.str();
}
inline std::string lightScalar(const std::string& name, const std::string& field, float value) {
    std::ostringstream text;
    text.imbue(std::locale::classic());
    text << std::setprecision(std::numeric_limits<float>::max_digits10)
         << "light " << quotedName(name) << ' ' << field << ' ' << value;
    return text.str();
}
}
