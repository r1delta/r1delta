//=============================================================================//
//
// Purpose: CTriggerCatapult refire delays for MAX_PLAYER_ARRAY_SDK entity
//          indices (docs/re/limits.md 1.5.5; docs/re/limits_impl.md).
//
// The stock m_flRefireDelay[17] lies inside the object and the launch path
// indexes it by entity index without a bound. The array moves to the old
// object end with MAX_PLAYER_ARRAY_SDK elements and the object grows; the
// network still sends the first 17 elements, so clients are unaffected.
//
//=============================================================================//
#ifndef SERVER_MAXPLAYERS_CATAPULT_H
#define SERVER_MAXPLAYERS_CATAPULT_H


#endif // SERVER_MAXPLAYERS_CATAPULT_H
