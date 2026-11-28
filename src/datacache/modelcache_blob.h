// Converted model companion sets and the R1MC serialized-result codec; no cache I/O.
#pragma once

#include "tier0/platform.h"
#include "filesystem/filebytes.h"
#include <array>
#include <span>
#include <string>

// Ordering is part of the R1MC wire format.
enum class ER2ModelFile { Mdl, Vvd, Vtx, Vvc, Phy, Count };

struct R2ModelSet_t
{
	std::array<FileBytes_t, static_cast<size_t>(ER2ModelFile::Count)> m_Files;
	std::vector<std::string> m_vecMaterials; // without "materials/" and ".vmt"
};

// A cached failure returns null and sets failed; malformed data returns null without it.
std::shared_ptr<const R2ModelSet_t> R2Model_DecodeBlob(std::span<const uint8> blob, bool& failed);
// A null set encodes the persistent failed-conversion marker.
std::vector<uint8> R2Model_EncodeBlob(const R2ModelSet_t* set);
