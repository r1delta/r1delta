//=============================================================================//
//
// Purpose: SDK bounded LZSS decoding; shared by runtime and standalone behavioral tests.
//
//=============================================================================//
#pragma once

#include "tier0/platform.h"
#include "tier1/lzss.h"

//
// Purpose: Bounded LZSS decoder with the stream format and results of TFO's
//          CLZSS::SafeUncompress (engine.dll+0x287800), plus the two bounds
//          the stock decoder lacks: it never reads past the compressed input
//          and never copies from before the start of the output.
//
// Stream: 'LZSS' id, 32-bit actual size, then groups of a command byte and
// eight items; bit set = back reference (12-bit distance minus one, 4-bit
// count minus one; count 1 ends the stream), bit clear = literal byte. The
// decoder fails (returns 0) when the stream would exceed the output size, the
// produced size differs from the header's, a reference reaches before the
// output, or the input ends before the end marker. Engine-free (unit tests).
//


// Id plus the 32-bit actual size.
constexpr size_t LZSS_HEADER_SIZE = sizeof(lzss_header_t);
static_assert(LZSS_HEADER_SIZE == 8);
// Back references reach at most this far behind the write position.
constexpr uint32 LZSS_MAX_DISTANCE = 4096;
// Input length when the caller does not know it: only the output and
// back-reference bounds apply.
constexpr size_t LZSS_INPUT_SIZE_UNKNOWN = SIZE_MAX;

// The actual size of an LZSS stream, 0 when the header is not LZSS (or the
// input is shorter than the header).
uint32 Sec_LzssGetActualSize(const uint8* pInput, size_t nInputSize);

// Decodes 'pInput' (header included, at most nInputSize bytes) into at most
// nOutputSize bytes. Returns the decoded size, or 0 on any failure.
uint32 Sec_LzssDecode(const uint8* pInput, size_t nInputSize, uint8* pOutput, uint32 nOutputSize);

// SDK input-bound propagation for native callers whose decoder ABI has no
// compressed-input length. Scopes nest per thread and match an exact pointer
// (or any pointer when pInput == nullptr, for engine callers that allocate a
// temporary compressed buffer internally after reading the wire length).
class CSecLzssInputScope
{
public:
	CSecLzssInputScope(const void* pInput, size_t nInputSize);
	~CSecLzssInputScope();
	CSecLzssInputScope(const CSecLzssInputScope&) = delete;
	CSecLzssInputScope& operator=(const CSecLzssInputScope&) = delete;

	static size_t CurrentSizeFor(const void* pInput);
private:
	const void* m_pPreviousInput;
	size_t m_nPreviousSize;
	bool m_bPreviousActive;
};

