#include "modelcache_blob.h"

#include <cstring>

constexpr uint32 R2MODEL_BLOB_MAGIC = 0x434D3152; // 'R1MC'
constexpr uint32 R2MODEL_BLOB_CONVERTED = 1;
constexpr uint32 R2MODEL_BLOB_FAILED = 2;
constexpr uint32 R2MODEL_MAX_MATERIALS = 1024;
constexpr uint32 R2MODEL_MAX_MATERIAL_NAME = 1024;
	// Blob: magic, kind, five u64 sizes, u32 material count, materials (u32
	// length + text), the five files.
std::shared_ptr<const R2ModelSet_t> R2Model_DecodeBlob(const std::span<const uint8> vecBlob, bool& bFailed)
	{
		bFailed = false;

		size_t nAt = 0;
		const auto copy = [&](void* pOut, const size_t nBytes)
		{
			if (nBytes > vecBlob.size() - nAt)
				return false;
			memcpy(pOut, vecBlob.data() + nAt, nBytes);
			nAt += nBytes;
			return true;
		};

		uint32 nMagic, nKind;
		if (!copy(&nMagic, sizeof(nMagic)) || nMagic != R2MODEL_BLOB_MAGIC || !copy(&nKind, sizeof(nKind)))
			return nullptr;
		if (nKind == R2MODEL_BLOB_FAILED)
		{
			bFailed = true;
			return nullptr;
		}

		std::array<uint64, static_cast<size_t>(ER2ModelFile::Count)> sizes;
		uint32 nMaterials;
		if (nKind != R2MODEL_BLOB_CONVERTED || !copy(sizes.data(), sizeof(sizes)) || !copy(&nMaterials, sizeof(nMaterials)) || nMaterials > R2MODEL_MAX_MATERIALS)
			return nullptr;

		auto pSet = std::make_shared<R2ModelSet_t>();
		for (uint32 i = 0; i < nMaterials; ++i)
		{
			uint32 nLength;
			if (!copy(&nLength, sizeof(nLength)) || nLength > R2MODEL_MAX_MATERIAL_NAME || nLength > vecBlob.size() - nAt)
				return nullptr;
			pSet->m_vecMaterials.emplace_back(reinterpret_cast<const char*>(vecBlob.data()) + nAt, nLength);
			nAt += nLength;
		}

		for (size_t i = 0; i < sizes.size(); ++i)
		{
			if (sizes[i] > vecBlob.size() - nAt)
				return nullptr;
			if (sizes[i])
				pSet->m_Files[i] = std::make_shared<const std::vector<uint8>>(vecBlob.begin() + nAt, vecBlob.begin() + nAt + sizes[i]);
			nAt += static_cast<size_t>(sizes[i]);
		}

		if (nAt != vecBlob.size() || !pSet->m_Files[static_cast<size_t>(ER2ModelFile::Mdl)]
			|| !pSet->m_Files[static_cast<size_t>(ER2ModelFile::Vvd)] || !pSet->m_Files[static_cast<size_t>(ER2ModelFile::Vtx)])
			return nullptr;
		return pSet;
	}

std::vector<uint8> R2Model_EncodeBlob(const R2ModelSet_t* pSet)
	{
		std::vector<uint8> vecBlob;
		const auto append = [&vecBlob](const void* pData, const size_t nBytes)
		{
			vecBlob.insert(vecBlob.end(), static_cast<const uint8*>(pData), static_cast<const uint8*>(pData) + nBytes);
		};

		append(&R2MODEL_BLOB_MAGIC, sizeof(R2MODEL_BLOB_MAGIC));
		const uint32 nKind = pSet ? R2MODEL_BLOB_CONVERTED : R2MODEL_BLOB_FAILED;
		append(&nKind, sizeof(nKind));
		if (pSet)
		{
			for (const FileBytes_t& pFile : pSet->m_Files)
			{
				const uint64 nSize = pFile ? pFile->size() : 0;
				append(&nSize, sizeof(nSize));
			}
			const uint32 nMaterials = static_cast<uint32>(pSet->m_vecMaterials.size());
			append(&nMaterials, sizeof(nMaterials));
			for (const std::string& svMaterial : pSet->m_vecMaterials)
			{
				const uint32 nLength = static_cast<uint32>(svMaterial.size());
				append(&nLength, sizeof(nLength));
				append(svMaterial.data(), svMaterial.size());
			}
			for (const FileBytes_t& pFile : pSet->m_Files)
			{
				if (pFile)
					append(pFile->data(), pFile->size());
			}
		}
		return vecBlob;
	}
