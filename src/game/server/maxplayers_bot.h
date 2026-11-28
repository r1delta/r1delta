//=============================================================================//
//
// Purpose: The bot think state array for MAX_CLIENTS_SDK entity indices
//          (docs/re/limits_impl.md, server_local.dll).
//
// Bot_Think (0x55AD30) keeps one 0x34-byte record per bot in a static array
// of 16 at 0xE065F0, indexed by 'entindex - 1' without a bound; the static
// constructor 0x5A140 builds the 16 records. Bots with entity index 17 and
// up overwrote the statics behind the array (ServerClass list nodes and
// entity factories, e.g. the 'point_push' factory at 0xE06ED8). The array
// moves to an SDK block of MAX_CLIENTS_SDK records near the module and the
// constructor builds all of them.
//
//=============================================================================//
#ifndef SERVER_MAXPLAYERS_BOT_H
#define SERVER_MAXPLAYERS_BOT_H


#endif // SERVER_MAXPLAYERS_BOT_H
