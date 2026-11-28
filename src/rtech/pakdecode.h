// IonLauncher RTech decoder (MIT, Copyright (c) 2021 R2Northstar and contributors).
// See THIRD_PARTY_NOTICES.txt for the complete license.
#pragma once
#include "tier0/platform.h"

namespace rtech {
enum PakDecodeMode_e { MODE_DISABLED = -1, MODE_RTECH, MODE_ZSTD };
struct alignas(8) RTechDecodeState_s {
    const byte* inputBuf;
    byte* outputBuf;
    uint64 inputMask;
    uint64 outputMask;
    size_t fileSize;
    size_t decompSize;
    uint64 inputInvMask;
    uint64 outputInvMask;
    uint32 headerOffset;
    PakDecodeMode_e decodeMode;
    uint64 inBufBytePos;
    uint64 outBufBytePos;
    size_t bufferSizeNeeded;
    uint64 currentByte;
    uint32 currentBit;
    uint32 dword6C;
    uint64 qword70;
    size_t compressedStreamSize;
    size_t decompressedStreamSize;
};
static_assert(sizeof(RTechDecodeState_s) == 0x88);
static_assert(offsetof(RTechDecodeState_s, headerOffset) == 0x40);
static_assert(offsetof(RTechDecodeState_s, decodeMode) == 0x44);
static_assert(offsetof(RTechDecodeState_s, inBufBytePos) == 0x48);
static_assert(offsetof(RTechDecodeState_s, outBufBytePos) == 0x50);
static_assert(offsetof(RTechDecodeState_s, qword70) == 0x70);
static_assert(offsetof(RTechDecodeState_s, compressedStreamSize) == 0x78);
static_assert(offsetof(RTechDecodeState_s, decompressedStreamSize) == 0x80);

// Input/output buffers must include the caller-owned zero/slack over-read tail;
// masks retain the decoder's power-of-two ring convention even for whole-file extraction.
size_t Pak_RTechDecoderInit(RTechDecodeState_s* decoder, const byte* fileBuffer,
                           uint64 inputMask, size_t dataSize, size_t dataOffset, size_t headerSize);
bool Pak_RTechStreamDecode(RTechDecodeState_s* decoder, size_t inLen, size_t outLen);
} // namespace rtech
