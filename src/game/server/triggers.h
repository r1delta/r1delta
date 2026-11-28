//=============================================================================//
// Purpose: Native server trigger geometry entrypoints.
//=============================================================================//
#ifndef SERVER_TRIGGERS_H
#define SERVER_TRIGGERS_H

struct AIVector_t;
class CBaseTrigger
{
public:
	CBaseTrigger() = delete;
	static bool PointIsWithin(void* pTrigger, const AIVector_t* pPoint);
};

#endif // SERVER_TRIGGERS_H
