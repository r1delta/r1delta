// Map entity metadata compatibility; event playback belongs to native Miles.
#pragma once
#include "tier0/platform.h"
#include <string>
#include <string_view>
#include <vector>

namespace r2audio {
// Derive soundscapes directly from trigger_soundscape play_event keys.
std::string BuildSoundscapeScript(std::string_view entities);
// Idempotently wire triggers to appended env_soundscape_triggerable entities.
// Preserves trailing partition NUL bytes and requires no bank or installation.
std::string RewriteSoundscapeTriggers(std::string_view entities, uint64* changed = nullptr);
}
