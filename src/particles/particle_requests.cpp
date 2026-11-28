#include "particle_requests.h"
#include "particle_convert.h"

#include <cctype>
#include <cstdlib>
#include <unordered_map>

namespace r2particles {
namespace {

#include "particle_requests.inc"

std::string Lower(std::string_view value)
{
    std::string out(value);
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

} // namespace

std::span<const ParticleRequest> ConversionRequests()
{
    return kParticleRequests;
}

bool ConversionDisabled()
{
    static const bool disabled = []()
    {
        const char* const value = std::getenv("R1DELTA_R2PORT_NO_PARTICLES");
        return value && value[0] == '1';
    }();
    return disabled;
}

bool ConvertedTargetName(std::string_view system, std::string& target)
{
    static const std::unordered_map<std::string, std::string> names = []()
    {
        std::unordered_map<std::string, std::string> result;
        const Options options;
        for (const ParticleRequest& request : kParticleRequests)
            result.emplace(Lower(request.system), TargetName(options, request.system));
        return result;
    }();

    if (ConversionDisabled())
        return false;
    const auto found = names.find(Lower(system));
    if (found == names.end())
        return false;
    target = found->second;
    return true;
}

} // namespace r2particles
