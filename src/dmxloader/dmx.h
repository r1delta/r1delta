// Origin: C:\Users\r3muxd\tmp\r2port\particles. R2 particle (PCF) converter bundled in r1delta under GPL-3.0.
// Minimal reader/writer for Source DMX binary 5 / pcf 2, the container both Titanfall (R1) and
// Titanfall 2 (R2) particle files use. Header, symbol table, element dictionary and attribute
// layouts follow the retail files.
#pragma once

#include "tier0/platform.h"
#include <string>
#include <vector>

namespace dmx {

enum Type : uint8 {
    kElement = 1, kInt, kFloat, kBool, kString, kVoid, kTime, kColor,
    kVector2, kVector3, kVector4, kQAngle, kQuaternion, kVMatrix,
    kArrayBase = 14,  // array type id = value type id + 14
    kElementArray = 15,
    kMaxType = 28,
};

struct Value {
    int32 i = 0;             // int, time, bool, element index (-1 null), external flag in ext
    float f[16] = {};               // float and tuple types
    uint8 c[4] = {};         // color
    std::string s;                  // string, external element id text
    std::vector<uint8> blob; // void
    bool external = false;          // element reference with GUID text instead of index
};

struct Attribute {
    std::string name;
    uint8 type = 0;
    std::vector<Value> values;      // exactly one for scalar types
    bool IsArray() const { return type > kArrayBase; }
};

struct Element {
    std::string type;
    std::string name;
    uint8 guid[16] = {};
    std::vector<Attribute> attrs;
    Attribute* Find(const std::string& attrName);
    const Attribute* Find(const std::string& attrName) const;
};

struct Document {
    std::vector<Element> elements;  // elements[0] is the root
};

bool Parse(const uint8* data, size_t size, Document& doc, std::string& error);
// Writes elements[0] as root. Every element is serialized, so callers prune first.
bool Write(const Document& doc, std::vector<uint8>& out, std::string& error);

} // namespace dmx
