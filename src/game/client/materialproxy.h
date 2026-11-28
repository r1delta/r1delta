//========= Copyright Valve Corporation, All rights reserved. ============//
#ifndef GAME_CLIENT_MATERIALPROXY_H
#define GAME_CLIENT_MATERIALPROXY_H

class IMaterial;
class KeyValues;

// TFO CPlayerLogoProxy sequence: the original Source proxy contract plus Clone.
class IMaterialProxy
{
public:
	virtual bool Init(IMaterial* pMaterial, KeyValues* pKeyValues) = 0;
	virtual void OnBind(void* pRenderable) = 0;
	virtual void Release() = 0;
	virtual IMaterial* GetMaterial() = 0;
	virtual IMaterialProxy* Clone(IMaterial* pMaterial) = 0;

protected:
	virtual ~IMaterialProxy() = default;
};

using MaterialProxyFactory_t = IMaterialProxy*(*)();

// client.dll native dictionary, vtable +0x88EE38. Slot 1 destroys the dictionary;
// it is not the stock Source IMaterialProxyFactory::DeleteProxy operation.
class CMaterialProxyDict
{
public:
	virtual IMaterialProxy* CreateProxy(const char* pName) = 0;
	virtual ~CMaterialProxyDict() = default;
	virtual void Add(const char* pName, MaterialProxyFactory_t pFactory) = 0;

	static CMaterialProxyDict* Get();

protected:
	CMaterialProxyDict() = delete;
};

#endif // GAME_CLIENT_MATERIALPROXY_H
