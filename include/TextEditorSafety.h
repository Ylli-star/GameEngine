#pragma once

#include <cstdint>

namespace TextEditorSafety {
constexpr std::uintmax_t maxEditableBytes = 8ull * 1024ull * 1024ull;
// The target path is intentionally irrelevant: re-clicking the current file
// also requires an explicit Save/Discard/Cancel decision.
inline bool requiresConfirmation(bool hasUnsavedBuffer) noexcept { return hasUnsavedBuffer; }
inline bool exceedsEditableLimit(std::uintmax_t bytes) noexcept { return bytes > maxEditableBytes; }
}
