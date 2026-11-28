//===========================================================================//
//
// Purpose: R1Delta build version identifiers. Each one can be overridden by
//          a /D compiler define (release CI stamps them).
//
//===========================================================================//
#ifndef R1DVERSION_H
#define R1DVERSION_H

// Connection and master server compatibility identifier. Release CI replaces
// this with the Git tag (for example "v2.13.1"). Keep it machine-readable: it
// is sent through delta_version and compared by the connect version gate.
#ifndef R1D_VERSION
#define R1D_VERSION "dev"
#endif // !R1D_VERSION

// Human-readable product label (for example "v3.11 for Workgroups"). Never
// sent through delta_version or the master server compatibility field.
#ifndef R1D_DISPLAY_VERSION
#define R1D_DISPLAY_VERSION "dev"
#endif // !R1D_DISPLAY_VERSION

// Oldest server version the server browser offers. R1Delta 5.0 is not network
// compatible with earlier builds (the connect handshake requires matching major.minor).
#ifndef R1D_MINIMUM_VERSION
#define R1D_MINIMUM_VERSION "v5.0.0"
#endif // !R1D_MINIMUM_VERSION

// Source revision the binary was built from; empty for local builds.
#ifndef R1D_COMMIT
#define R1D_COMMIT ""
#endif // !R1D_COMMIT

#endif // R1DVERSION_H
