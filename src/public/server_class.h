//=============================================================================//
// Purpose: Native server network-class record (TFO 2017).
//=============================================================================//
#ifndef SERVER_CLASS_H
#define SERVER_CLASS_H

#include "tier0/platform.h"

class SendTable;

class ServerClass
{
public:
	ServerClass() = default;
	ServerClass(const char* pNetworkName, SendTable* pTable);

	const char* GetName() const { return m_pNetworkName; }

	const char* m_pNetworkName;
	SendTable* m_pTable;
	ServerClass* m_pNext;
	int m_ClassID;
	int m_InstanceBaselineIndex;
};

static_assert(sizeof(ServerClass) == 0x20);
static_assert(offsetof(ServerClass, m_pTable) == 0x08);
static_assert(offsetof(ServerClass, m_pNext) == 0x10);
static_assert(offsetof(ServerClass, m_ClassID) == 0x18);
static_assert(offsetof(ServerClass, m_InstanceBaselineIndex) == 0x1C);

#endif // SERVER_CLASS_H
