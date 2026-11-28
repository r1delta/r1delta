// Conversion selection metadata shared by particle building and entity rewriting.
#pragma once

#include <span>
#include <string>
#include <string_view>

namespace r2particles {

struct ParticleRequest { const char* system; const char* file; };

// Static catalog view: original spelling and source order, without allocation or copying.
std::span<const ParticleRequest> ConversionRequests();
// Process-lifetime selection state shared by adapter registration and target rewriting.
bool ConversionDisabled();
bool ConvertedTargetName(std::string_view system, std::string& target);

} // namespace r2particles
