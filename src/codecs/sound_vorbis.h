//=============================================================================//
//
// Purpose: The Ogg Vorbis decoder linked into TFO filesystem_stdio.dll
//          (libvorbisfile 1.3), which the filesystem uses to stream the
//          engine's Ogg sounds. Only the four functions the filesystem itself
//          calls are in the module.
// docs/re/rendering_audio.md, section "Sound sources".
//
//=============================================================================//
#ifndef SOUND_VORBIS_H
#define SOUND_VORBIS_H

#include "tier0/platform.h"

//-----------------------------------------------------------------------------
// Purpose: libvorbisfile's OggVorbis_File. Opaque except for the fields
//          ov_clear (filesystem_stdio.dll+0xC6B10) frees, which give the
//          layout: 'links' +0x40, 'pcmlengths' +0x60, 'vi' +0x68, 'vc' +0x70
//-----------------------------------------------------------------------------
struct OggVorbisFile_t
{
	alignas(8) uint8 m_Data[0x348];
};

constexpr ptrdiff_t OGGVORBISFILE_SEEKABLE_OFFSET = 0x08;
constexpr ptrdiff_t OGGVORBISFILE_LINKS_OFFSET = 0x40;
constexpr ptrdiff_t OGGVORBISFILE_PCMLENGTHS_OFFSET = 0x60;
constexpr ptrdiff_t OGGVORBISFILE_VI_OFFSET = 0x68;
constexpr ptrdiff_t OGGVORBISFILE_VC_OFFSET = 0x70;

// vorbis_info: the fields read here ('long' is 32 bits on Win64).
struct VorbisInfo_t
{
	int m_nVersion;
	int m_nChannels;
	int m_nRate;
};

// vorbis_comment.
struct VorbisComment_t
{
	char** m_ppUserComments;
	int* m_pCommentLengths;
	int m_nComments;
	char* m_pszVendor;
};

// ov_callbacks.
struct OvCallbacks_t
{
	size_t(*m_pfnRead)(void* pBuffer, size_t nSize, size_t nCount, void* pDataSource);
	int(*m_pfnSeek)(void* pDataSource, int64 nOffset, int nWhence);
	int(*m_pfnClose)(void* pDataSource);
	long(*m_pfnTell)(void* pDataSource);
};

// OV_HOLE: a gap in the stream; the next read continues after it.
constexpr long VORBIS_OV_HOLE = -3;

/* ==== VORBISFILE ====================================================================================================================================================== */
inline int(*v_ov_open_callbacks)(void* pDataSource, OggVorbisFile_t* pFile, const char* pInitial, long nInitialBytes, OvCallbacks_t callbacks);
inline int(*v_ov_clear)(OggVorbisFile_t* pFile);
inline int(*v_ov_pcm_seek)(OggVorbisFile_t* pFile, int64 nFrame);
// Interleaved PCM in Vorbis channel order; returns bytes, 0 at the end.
inline long(*v_ov_read)(OggVorbisFile_t* pFile, char* pBuffer, int nLength, int bBigEndian, int nWordSize, int bSigned, int* pBitstream);


#endif // SOUND_VORBIS_H
