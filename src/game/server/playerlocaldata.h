//========= Copyright Valve Corporation, All rights reserved. ============//
#ifndef PLAYERLOCALDATA_H
#define PLAYERLOCALDATA_H

#include "tier0/platform.h"

// Complete four-entry native CPlayerLocalData callback table at server+92C3A8.
// The constructor installs it at player+D78. Entries 0/1/2/3 set native
// change flags 1/0x201/0x100/0x100; entry 1 also resets the change accessor.
// [INFERENCE] Names describe effects, not recovered original symbols.
// Native callers pass the changed field in RDX; all four bodies ignore it.
// The void return discards incidental RAX; unused parameter/return schemas of
// entries without a surviving caller are behaviorally callable subsets.
class CPlayerLocalData
{
public:
	CPlayerLocalData(const CPlayerLocalData&) = delete;
	CPlayerLocalData& operator=(const CPlayerLocalData&) = delete;
	virtual void NetworkStateChanged(void* variable) = 0;                 // +4E6730
	virtual void NetworkStateChangedAndResetAccessor(void* variable) = 0; // +4E66D0
	virtual void NetworkStateChangedPredicted(void* variable) = 0;        // +4E67D0
	virtual void NetworkStateChangedPredictedAlternate(void* variable) = 0; // +4E6780
protected:
	CPlayerLocalData() = delete;
	~CPlayerLocalData() = default;
};

#endif // PLAYERLOCALDATA_H
