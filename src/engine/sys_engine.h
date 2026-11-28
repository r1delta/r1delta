//===== Copyright 1996-2005, Valve Corporation, All rights reserved. ======//
//
// Purpose: 
//
//===========================================================================//


#ifndef SYS_ENGINE_H
#define SYS_ENGINE_H
#include "engine/iengine.h"
#include "tier0/platform.h"

//-----------------------------------------------------------------------------
// Purpose: 
//-----------------------------------------------------------------------------
class CEngine : public IEngine
{
public:
	CEngine() = delete;
	CEngine(const CEngine&) = delete;
	CEngine& operator=(const CEngine&) = delete;

	bool			Load( bool dedicated, const char *basedir );

	virtual void	Unload( void );
	virtual EngineState_t GetState( void );
	virtual void	SetNextState( EngineState_t iNextState );

	void			Frame( void );

	float			GetFrameTime( void );
	float			GetEngineFrameTime() override;
	float			GetCurTime( void );
	

	int				GetQuitting( void );
	void			SetQuitting( int quittype );
	void InitializePlaylists() override;
	void UpdatePlaylists() override;
	int GetPlaylistVersion() override;
	const char *GetPlaylistByIndex(int index) override;

private:
	bool			FilterTime( float t );
public:

	int				m_nQuitting;

	EngineState_t	m_nDLLState;
	EngineState_t	m_nNextDLLState;

	double			m_flCurrentTime;
	float			m_flFrameTime;
	float m_flEngineFrameTime;
	double			m_flPreviousTime;
	float			m_flFilteredTime;

private:
	~CEngine() override;
};

static_assert(offsetof(CEngine, m_nQuitting) == 8);
static_assert(offsetof(CEngine, m_nDLLState) == 12);
static_assert(offsetof(CEngine, m_nNextDLLState) == 16);
static_assert(offsetof(CEngine, m_flCurrentTime) == 24);
static_assert(offsetof(CEngine, m_flFrameTime) == 32);
static_assert(offsetof(CEngine, m_flEngineFrameTime) == 36);
static_assert(offsetof(CEngine, m_flPreviousTime) == 40);
static_assert(offsetof(CEngine, m_flFilteredTime) == 48);

#endif // SYS_ENGINE_H
