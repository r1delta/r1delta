// See soundscape_r2_convert.h.
#include "tier0/platform.h"
#include "soundscape_r2_convert.h"

#include <map>
#include <set>

namespace r2audio {
namespace {

constexpr char kDspSoundscape[] = "r2ss_dsp";
constexpr char kEnvPrefix[] = "r2env_";
constexpr char kSoundscapePrefix[] = "r2ss_";

std::string Lower(std::string_view v) {
    std::string out(v);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return out;
}


struct Block {
    size_t begin, end;  // [begin, end) covers '{' .. '}'
};

// Top level blocks of an entity text; quotes may contain braces.
bool SplitBlocks(std::string_view text, std::vector<Block>& blocks) {
    bool inQuote = false;
    size_t open = std::string::npos;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (inQuote) {
            if (c == '"') inQuote = false;
            else if (c == '\n') return false;
            continue;
        }
        if (c == '"') {
            inQuote = true;
        } else if (c == '/' && i + 1 < text.size() && text[i + 1] == '/') {
            while (i < text.size() && text[i] != '\n') ++i;
        } else if (c == '{') {
            if (open != std::string::npos) return false;
            open = i;
        } else if (c == '}') {
            if (open == std::string::npos) return false;
            blocks.push_back({open, i + 1});
            open = std::string::npos;
        }
    }
    return open == std::string::npos && !inQuote;
}

struct KeyValue {
    std::string key, value;
};

std::vector<KeyValue> ParseBlock(std::string_view block) {
    std::vector<KeyValue> out;
    size_t i = 0;
    auto quoted = [&](std::string& value) {
        while (i < block.size() && block[i] != '"') {
            if (block[i] == '/' && i + 1 < block.size() && block[i + 1] == '/')
                while (i < block.size() && block[i] != '\n') ++i;
            else
                ++i;
        }
        if (i >= block.size()) return false;
        const size_t start = ++i;
        while (i < block.size() && block[i] != '"') ++i;
        if (i >= block.size()) return false;
        value.assign(block.substr(start, i - start));
        ++i;
        return true;
    };
    while (i < block.size()) {
        KeyValue kv;
        if (!quoted(kv.key) || !quoted(kv.value)) break;
        out.push_back(std::move(kv));
    }
    return out;
}

const std::string* Find(const std::vector<KeyValue>& kvs, std::string_view key) {
    for (const KeyValue& kv : kvs)
        if (kv.key == key) return &kv.value;
    return nullptr;
}

}  // namespace


std::string BuildSoundscapeScript(std::string_view text) {
    std::vector<Block> blocks;
    if (!SplitBlocks(text, blocks)) return {};
    std::map<std::string, std::string> events;
    bool hasTriggers = false;
    for (const Block& block : blocks) {
        const auto kvs = ParseBlock(text.substr(block.begin, block.end - block.begin));
        const std::string* cls = Find(kvs, "classname");
        if (!cls || *cls != "trigger_soundscape") continue;
        hasTriggers = true;
        const std::string* event = Find(kvs, "play_event");
        if (event && !event->empty()) events.emplace(Lower(*event), *event);
    }
    if (!hasTriggers) return {};
    std::string out = "\"r2ss_dsp\"\n{\n\t\"dsp\" \"1\"\n\t\"dsp_volume\" \".15\"\n}\n";
    for (const auto& event : events) {
        out += "\"r2ss_" + event.first + "\"\n{\n\t\"dsp\" \"1\"\n\t\"dsp_volume\" \".15\"\n";
        out += "\t\"playlooping\" \"" + event.second + "\"\n}\n";
    }
    return out;
}

std::string RewriteSoundscapeTriggers(std::string_view text, uint64* changed) {
    if (changed) *changed = 0;
    const std::string_view original = text;
    // Entity partitions end with a NUL (the engine concatenates them and stops parsing at the first NUL). Edits and appended
    // entities go before it, otherwise every partition after this one (the _spawn.ent that follows _snd.ent) is cut off.
    size_t trailingNul = 0;
    while (trailingNul < text.size() && text[text.size() - 1 - trailingNul] == '\0') ++trailingNul;
    text.remove_suffix(trailingNul);
    std::vector<Block> blocks;
    if (!SplitBlocks(text, blocks)) return std::string(original);

    struct Edit {
        size_t insertAt;
        std::string line;
    };
    std::vector<Edit> edits;
    std::map<std::string, std::string> envs;      // soundscape name -> origin of the first trigger that uses it
    std::set<std::string> existingTargets;
    for (const Block& b : blocks) {
        const auto kvs = ParseBlock(text.substr(b.begin, b.end - b.begin));
        const std::string* cls = Find(kvs, "classname");
        const std::string* target = Find(kvs, "targetname");
        if (cls && *cls == "env_soundscape_triggerable" && target) existingTargets.insert(*target);
    }
    const char* newline = text.find("\r\n") != std::string_view::npos ? "\r\n" : "\n";
    for (const Block& b : blocks) {
        const auto kvs = ParseBlock(text.substr(b.begin, b.end - b.begin));
        const std::string* cls = Find(kvs, "classname");
        if (!cls || *cls != "trigger_soundscape" || Find(kvs, "soundscape")) continue;
        std::string soundscape = kDspSoundscape;
        if (const std::string* event = Find(kvs, "play_event")) {
            if (!event->empty())
                soundscape = kSoundscapePrefix + Lower(*event);
        }
        const std::string* origin = Find(kvs, "origin");
        envs.emplace(soundscape, origin ? *origin : "0 0 0");
        // Insert before the closing brace, on its own line.
        std::string line = std::string("\"soundscape\" \"") + kEnvPrefix + soundscape + "\"" + newline;
        edits.push_back({b.end - 1, std::move(line)});
    }
    if (edits.empty()) return std::string(original);

    std::string out;
    out.reserve(text.size() + edits.size() * 48 + envs.size() * 220);
    size_t cursor = 0;
    for (const Edit& e : edits) {
        out.append(text.substr(cursor, e.insertAt - cursor));
        // keep the closing brace on its own line: if the character before it is not a newline add one first
        if (e.insertAt > 0 && text[e.insertAt - 1] != '\n') out += newline;
        out += e.line;
        cursor = e.insertAt;
    }
    out.append(text.substr(cursor));
    if (!out.empty() && out.back() != '\n') out += newline;
    for (const auto& env : envs) {
        const std::string target = kEnvPrefix + env.first;
        if (existingTargets.count(target)) continue;
        out += std::string("{") + newline;
        out += "\"StartDisabled\" \"0\"" + std::string(newline);
        out += "\"requireLOS\" \"0\"" + std::string(newline);
        out += "\"radius\" \"128\"" + std::string(newline);
        out += "\"origin\" \"" + env.second + "\"" + newline;
        out += "\"soundscape\" \"" + env.first + "\"" + newline;
        out += "\"targetname\" \"" + target + "\"" + newline;
        out += "\"classname\" \"env_soundscape_triggerable\"" + std::string(newline);
        out += std::string("}") + newline;
    }
    if (changed) *changed = edits.size();
    out.append(trailingNul, '\0');
    return out;
}

}  // namespace r2audio
