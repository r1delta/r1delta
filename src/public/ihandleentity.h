//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
//=============================================================================//

#ifndef IHANDLEENTITY_H
#define IHANDLEENTITY_H
#ifdef _WIN32
#pragma once
#endif


class CBaseHandle;


// An IHandleEntity-derived class can go into an entity list and use ehandles.
class IHandleEntity
{
protected:
	virtual ~IHandleEntity();
public:
	IHandleEntity() = delete;
	IHandleEntity(const IHandleEntity&) = delete;
	IHandleEntity& operator=(const IHandleEntity&) = delete;
	virtual void SetRefEHandle( const CBaseHandle &handle ) = 0;
	virtual const CBaseHandle& GetRefEHandle() const = 0;
};
static_assert(sizeof(IHandleEntity) == sizeof(void*));


#endif // IHANDLEENTITY_H
