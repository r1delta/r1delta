//=============================================================================//
// Purpose: Native server entity input variant storage.
//=============================================================================//
#ifndef SERVER_VARIANT_T_H
#define SERVER_VARIANT_T_H
#include "tier0/platform.h"

// TFO's variant_t (24 bytes): value at +0, EHANDLE sentinel at +16, field
// type at +20.
constexpr size_t SERVER_VARIANT_VALUE_BYTES = 16;
struct ServerVariant_t
{
	unsigned char m_Value[SERVER_VARIANT_VALUE_BYTES];
	int m_hEntity;
	int m_nFieldType;
};
static_assert(offsetof(ServerVariant_t, m_hEntity) == 16);
static_assert(offsetof(ServerVariant_t, m_nFieldType) == 20);
static_assert(sizeof(ServerVariant_t) == 24);

#endif // SERVER_VARIANT_T_H
