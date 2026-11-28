//========= Copyright Valve Corporation, All rights reserved. ============//
//
// Purpose: 
//
// NetAdr.cpp: implementation of the CNetAdr class.
//
//===========================================================================//
#if defined( _WIN32 ) && !defined( _X360 )
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#endif

#include "tier0/dbg.h"
#include "tier1/netadr.h"
#include "tier1/strtools.h"

#if defined( _WIN32 ) && !defined( _X360 )
typedef int socklen_t;
#elif !defined( _X360 )
#include <arpa/inet.h> // inet_pton(), inet_ntop()
#include <netinet/in.h> // ntohs()
#include <netdb.h>		// gethostbyname()
#include <sys/socket.h>	// getsockname()
#endif

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

//////////////////////////////////////////////////////////////////////
// Construction/Destruction
//////////////////////////////////////////////////////////////////////

static bool NetAdr_IsMappedIpv4( const unsigned char *ip )
{
	static const unsigned char prefix[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF };
	return memcmp( ip, prefix, sizeof( prefix ) ) == 0;
}

bool netadr_t::IsIPv4Mapped() const
{
	return type == NA_IP && NetAdr_IsMappedIpv4( ip );
}

static bool NetAdr_IsUnspecified( const unsigned char *ip )
{
	static const unsigned char zero[16] = {};
	return memcmp( ip, zero, sizeof( zero ) ) == 0 ||
		( NetAdr_IsMappedIpv4( ip ) && memcmp( ip + 12, zero, 4 ) == 0 );
}

bool netadr_t::CompareAdr (const netadr_t &a, bool onlyBase) const
{
	if ( a.type != type )
		return false;

	if ( type == NA_LOOPBACK )
		return true;

	if ( type == NA_IP )
	{
		if ( !onlyBase && (port != a.port) )
			return false;

		if ( memcmp( a.ip, ip, sizeof( ip ) ) == 0 )
			return true;
	}

	return false;
}

bool netadr_t::CompareClassBAdr (const netadr_t &a) const
{
	if ( a.type != type )
		return false;

	if ( type == NA_LOOPBACK )
		return true;

	if ( type == NA_IP && NetAdr_IsMappedIpv4( ip ) && NetAdr_IsMappedIpv4( a.ip ) )
	{
		if (a.ip[12] == ip[12] && a.ip[13] == ip[13] )
			return true;
	}

	return false;
}

bool netadr_t::CompareClassCAdr (const netadr_t &a) const
{
	if ( a.type != type )
		return false;

	if ( type == NA_LOOPBACK )
		return true;

	if ( type == NA_IP && NetAdr_IsMappedIpv4( ip ) && NetAdr_IsMappedIpv4( a.ip ) )
	{
		if (a.ip[12] == ip[12] && a.ip[13] == ip[13] && a.ip[14] == ip[14] )
			return true;
	}

	return false;
}
// reserved addresses are not routeable, so they can all be used in a LAN game
bool netadr_t::IsReservedAdr () const
{
	if ( type == NA_LOOPBACK )
		return true;

	if ( type == NA_IP )
	{
		if ( !NetAdr_IsMappedIpv4( ip ) )
		{
			return IsLocalhost() || NetAdr_IsUnspecified( ip ) ||
				( ip[0] & 0xFE ) == 0xFC || // fc00::/7 is private
				( ip[0] == 0xFE && ( ip[1] & 0xC0 ) == 0x80 ); // fe80::/10 is link-local
		}
		if ( (ip[12] == 10) ||									// 10.x.x.x is reserved
			 (ip[12] == 127) ||									// 127.x.x.x 
			 (ip[12] == 172 && ip[13] >= 16 && ip[13] <= 31) ||	// 172.16.x.x  - 172.31.x.x 
			 (ip[12] == 192 && ip[13] == 168) ) 					// 192.168.x.x
			return true;
	}
	return false;
}

const char * netadr_t::ToString( bool onlyBase ) const
{
	// Select a static buffer
	static	char	s[4][64];
	static int slot = 0;
	int useSlot = ( slot++ ) % 4;

	// Render into it
	ToString( s[useSlot], sizeof(s[0]), onlyBase );

	// Pray the caller uses it before it gets clobbered
	return s[useSlot];
}

void netadr_t::ToString( char *pchBuffer, uint32 unBufferSize, bool onlyBase ) const
{

	if (type == NA_LOOPBACK)
	{
		V_strncpy( pchBuffer, "loopback", unBufferSize );
	}
	else if (type == NA_IP)
	{
		if ( NetAdr_IsMappedIpv4( ip ) )
		{
			if ( onlyBase )
			{
				V_snprintf( pchBuffer, unBufferSize, "%i.%i.%i.%i", ip[12], ip[13], ip[14], ip[15]);
			}
			else
			{
				V_snprintf( pchBuffer, unBufferSize, "%i.%i.%i.%i:%i", ip[12], ip[13], ip[14], ip[15], ntohs(port));
			}
		}
		else
		{
			char address[INET6_ADDRSTRLEN];
			if ( !inet_ntop( AF_INET6, ip, address, sizeof( address ) ) )
			{
				V_strncpy( pchBuffer, "unknown", unBufferSize );
				return;
			}
			if ( onlyBase )
				V_strncpy( pchBuffer, address, unBufferSize );
			else
				V_snprintf( pchBuffer, unBufferSize, "[%s]:%i", address, ntohs(port) );
		}
	}
	else
	{
		V_strncpy( pchBuffer, "unknown", unBufferSize );
	}
}

bool netadr_t::IsLocalhost() const
{
	// are we 127.0.0.1 ?
	if ( type != NA_IP )
		return false;
	static const unsigned char localhost[16] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
	return memcmp( ip, localhost, sizeof( ip ) ) == 0 ||
		( NetAdr_IsMappedIpv4( ip ) && ip[12] == 127 && ip[13] == 0 && ip[14] == 0 && ip[15] == 1 );
}

bool netadr_t::IsLoopback() const
{
	// are we useding engine loopback buffers
	return type == NA_LOOPBACK;
}

void netadr_t::Clear()
{
	Q_memset( ip, 0, sizeof( ip ) );
	Q_memset( m_Unknown0016, 0, sizeof( m_Unknown0016 ) );
	port = 0;
	type = NA_NULL;
}

void netadr_t::SetIP(uint8 b1, uint8 b2, uint8 b3, uint8 b4)
{
	Q_memset( ip, 0, sizeof( ip ) );
	ip[10] = ip[11] = 0xFF;
	ip[12] = b1;
	ip[13] = b2;
	ip[14] = b3;
	ip[15] = b4;
}

void netadr_t::SetIP(uint unIP)
{
	SetIP( (uint8)(unIP >> 24), (uint8)(unIP >> 16), (uint8)(unIP >> 8), (uint8)unIP );
}

void netadr_t::SetType(netadrtype_t newtype)
{
	type = newtype;
}

netadrtype_t netadr_t::GetType() const
{
	return type;
}

unsigned short netadr_t::GetPort() const
{
	return BigShort( port );
}

unsigned int netadr_t::GetIPNetworkByteOrder() const
{
	if ( !NetAdr_IsMappedIpv4( ip ) )
		return 0;
	unsigned int address;
	Q_memcpy( &address, ip + 12, sizeof( address ) );
	return address;
}

unsigned int netadr_t::GetIPHostByteOrder() const
{
	return BigDWord( GetIPNetworkByteOrder() );
}

void netadr_t::ToSockadr (struct sockaddr * s) const
{
	if ( type == NA_IP && !NetAdr_IsMappedIpv4( ip ) )
	{
		struct sockaddr_in6 *s6 = (struct sockaddr_in6 *)s;
		Q_memset( s6, 0, sizeof( *s6 ) );
		s6->sin6_family = AF_INET6;
		s6->sin6_port = port;
		Q_memcpy( &s6->sin6_addr, ip, sizeof( ip ) );
	}
	else
	{
		Q_memset( s, 0, sizeof( struct sockaddr ) );
		if ( type == NA_IP )
		{
			((struct sockaddr_in*)s)->sin_family = AF_INET;
			((struct sockaddr_in*)s)->sin_addr.s_addr = GetIPNetworkByteOrder();
			((struct sockaddr_in*)s)->sin_port = port;
		}
		else if ( type == NA_LOOPBACK )
		{
			((struct sockaddr_in*)s)->sin_family = AF_INET;
			((struct sockaddr_in*)s)->sin_port = port;
			((struct sockaddr_in*)s)->sin_addr.s_addr = htonl( INADDR_LOOPBACK );
		}
	}
}

bool netadr_t::SetFromSockadr(const struct sockaddr * s)
{
	Clear();
	if (s->sa_family == AF_INET)
	{
		type = NA_IP;
		SetIP( ntohl( ((const struct sockaddr_in *)s)->sin_addr.s_addr ) );
		port = ((const struct sockaddr_in *)s)->sin_port;
		return true;
	}
	else if (s->sa_family == AF_INET6)
	{
		const struct sockaddr_in6 *s6 = (const struct sockaddr_in6 *)s;
		// netadr_t has no scope-id storage; do not silently discard a socket's zone.
		if ( s6->sin6_scope_id != 0 )
			return false;
		type = NA_IP;
		Q_memcpy( ip, &s6->sin6_addr, sizeof( ip ) );
		port = s6->sin6_port;
		return true;
	}
	return false;
}

bool netadr_t::IsValid() const
{
	return port != 0 && IsBaseAdrValid();
}

bool netadr_t::IsBaseAdrValid() const
{
	return type == NA_LOOPBACK || ( type == NA_IP && !NetAdr_IsUnspecified( ip ) );
}

#ifdef _WIN32
#undef SetPort	// get around stupid WINSPOOL.H macro
#endif

void netadr_t::SetPort(unsigned short newport)
{
	port = BigShort( newport );
}

bool netadr_t::SetFromString( const char *pch, bool bUseDNS )
{
	Clear();
	type = NA_IP;

	Assert( pch );		// invalid to call this with NULL pointer; fix your code bug!
	if ( !pch )			// but let's not crash
		return false;

	char address[ 128 ];
	if ( V_strlen( pch ) >= sizeof( address ) )
		return false;
	V_strcpy_safe( address, pch );
	netadrtype_t addressType = NA_IP;

	if ( !V_strnicmp( address, "loopback", 8 ) && ( address[8] == '\0' || address[8] == ':' ) )
	{
		char newaddress[ 128 ];
		addressType = NA_LOOPBACK;
		V_strcpy_safe( newaddress, "127.0.0.1" );
		V_strcat_safe( newaddress, address + 8 ); // copy anything after "loopback"

		V_strcpy_safe( address, newaddress );
	}

	if ( !V_strnicmp( address, "localhost", 9 ) && ( address[9] == '\0' || address[9] == ':' ) )
	{
		V_memcpy( address, "127.0.0.1", 9 ); // Note use of memcpy allows us to keep the colon and rest of string since localhost and 127.0.0.1 are both 9 characters.
	}

	char *host = address;
	char *pchPort = NULL;
	if ( host[0] == '[' )
	{
		char *end = strchr( ++host, ']' );
		if ( !end || ( end[1] != '\0' && end[1] != ':' ) )
			return false;
		if ( end[1] == ':' )
			pchPort = end + 2;
		*end = '\0';
	}
	else
	{
		char *pchColon = strchr( host, ':' );
		if ( pchColon && !strchr( pchColon + 1, ':' ) )
		{
			*pchColon = '\0';
			pchPort = pchColon + 1;
		}
	}

	unsigned int nPort = 0;
	if ( pchPort )
	{
		if ( !*pchPort )
			return false;
		for ( const char *digit = pchPort; *digit; ++digit )
		{
			if ( *digit < '0' || *digit > '9' )
				return false;
			nPort = nPort * 10 + ( *digit - '0' );
			if ( nPort > 65535 )
				return false;
		}
	}
	if ( !*host )
		return false;

	struct in6_addr ipv6;
	if ( inet_pton( AF_INET6, host, &ipv6 ) == 1 )
	{
		Q_memcpy( ip, &ipv6, sizeof( ip ) );
		SetPort( (uint16)nPort );
		type = addressType;
		return true;
	}
	// The native address layout has no room for an IPv6 scope identifier.
	if ( strchr( host, ':' ) || strchr( host, '%' ) )
		return false;

	// Starts with a number and has a dot
	if ( host[0] >= '0' && 
		 host[0] <= '9' && 
		 strchr( host, '.' ) )
	{
		int n1 = -1, n2 = -1, n3 = -1, n4 = -1, nEnd = 0;
		int nRes = sscanf( host, "%d.%d.%d.%d%n", &n1, &n2, &n3, &n4, &nEnd );
		if (
			nRes != 4 || host[nEnd] != '\0'
			|| n1 < 0 || n1 > 255
			|| n2 < 0 || n2 > 255
			|| n3 < 0 || n3 > 255
			|| n4 < 0 || n4 > 255
		)
			return false;
		SetIP( n1, n2, n3, n4 );
		SetPort( ( uint16 ) nPort );
		type = addressType;
		return true;
	}

	if ( bUseDNS )
	{
// X360TBD:
	// dgoodenough - since this is skipped on X360, seems reasonable to skip as well on PS3
	// PS3_BUILDFIX
	// FIXME - Leap of faith, this works without asserting on X360, so I assume it will on PS3
#if !defined( _X360 ) && !defined( _PS3 )
		// DNS it base name
		struct addrinfo hints = {};
		hints.ai_family = AF_UNSPEC;
		hints.ai_socktype = SOCK_DGRAM;
		struct addrinfo *addresses = NULL;
		if ( getaddrinfo( host, NULL, &hints, &addresses ) != 0 )
			return false;

		bool success = false;
		for ( const struct addrinfo *entry = addresses; entry; entry = entry->ai_next )
		{
			if ( SetFromSockadr( entry->ai_addr ) )
			{
				// Set Port to whatever was specified after the colon
				SetPort( (uint16)nPort );
				type = addressType;
				success = true;
				break;
			}
		}
		freeaddrinfo( addresses );
		return success;
#else
		Assert( 0 );
		return false;
#endif
	}

	return false;
}

bool netadr_t::operator<(const netadr_t &netadr) const
{
	if ( type != netadr.type )
		return netadr.type < type;
	const int comparison = memcmp( netadr.ip, ip, sizeof( ip ) );
	if ( comparison != 0 )
		return comparison < 0;
	return ( netadr.port < port );
}


void netadr_t::SetFromSocket( int hSocket )
{	
	// dgoodenough - since this is skipped on X360, seems reasonable to skip as well on PS3
	// PS3_BUILDFIX
	// FIXME - Leap of faith, this works without asserting on X360, so I assume it will on PS3
#if !defined( _X360 ) && !defined( _PS3 )
	Clear();
	type = NA_IP;

	struct sockaddr_storage address;
	socklen_t namelen = sizeof(address);
	if ( getsockname( hSocket, (struct sockaddr *)&address, &namelen) == 0 )
	{
		SetFromSockadr( reinterpret_cast<const sockaddr*>( &address ) );
	}
#else
	Assert(0);
#endif
}
