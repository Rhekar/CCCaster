#include "IpAddrPort.hpp"
#include "Exceptions.hpp"
#include "ErrorStrings.hpp"

#include <winsock2.h>
#include <windows.h>
#include <ws2tcpip.h>



using namespace std;


shared_ptr<addrinfo> getAddrInfo ( const string& addr, uint16_t port, bool isV4, bool passive )
{
    addrinfo addrConf, *addrRes = 0;
    ZeroMemory ( &addrConf, sizeof ( addrConf ) );

    addrConf.ai_family = ( isV4 ? AF_INET : AF_INET6 );

    addrConf.ai_socktype = SOCK_STREAM; // Request one result per address.

    if ( passive )
        addrConf.ai_flags = AI_PASSIVE;

    int error = getaddrinfo ( addr.empty() ? 0 : addr.c_str(), format ( port ).c_str(), &addrConf, &addrRes );

    if ( error != 0 )
        THROW_WIN_EXCEPTION ( error, ERROR_INVALID_HOSTNAME, "", addr );

    return shared_ptr<addrinfo> ( addrRes, freeaddrinfo );
}

string getAddrFromSockAddr ( const sockaddr *sa )
{
    char addr[INET6_ADDRSTRLEN] = {};
    if ( sa->sa_family == AF_INET )
        return inet_ntop ( AF_INET, &reinterpret_cast<const sockaddr_in *> ( sa )->sin_addr, addr, sizeof ( addr ) )
               ? addr : "";

    const auto& in6 = *reinterpret_cast<const sockaddr_in6 *> ( sa );
    if ( IN6_IS_ADDR_V4MAPPED ( &in6.sin6_addr ) )
    {
        // Keep IPv4 peers in the existing dotted-decimal format on dual-stack listeners.
        return inet_ntop ( AF_INET, in6.sin6_addr.s6_addr + 12, addr, sizeof ( addr ) ) ? addr : "";
    }

    if ( !inet_ntop ( AF_INET6, &in6.sin6_addr, addr, sizeof ( addr ) ) )
        return "";
    return in6.sin6_scope_id ? string ( addr ) + '%' + to_string ( in6.sin6_scope_id ) : addr;
}

uint16_t getPortFromSockAddr ( const sockaddr *sa )
{
    if ( sa->sa_family == AF_INET )
        return ntohs ( ( ( sockaddr_in * ) sa )->sin_port );
    else
        return ntohs ( ( ( sockaddr_in6 * ) sa )->sin6_port );
}

IpAddrPort::IpAddrPort ( const string& addrPort )
{
    if ( addrPort.empty() )
        return;

    size_t separator = addrPort.find ( ':' );
    if ( addrPort.front() == '[' )
    {
        const size_t close = addrPort.find ( ']' );
        if ( close == string::npos || close + 1 >= addrPort.size() || addrPort[close + 1] != ':' )
            THROW_EXCEPTION ( "addrPort=%s", ERROR_INVALID_ADDR_PORT, addrPort );
        addr = addrPort.substr ( 1, close - 1 );
        if ( addr.find ( ':' ) == string::npos )
            THROW_EXCEPTION ( "addrPort=%s", ERROR_INVALID_ADDR_PORT, addrPort );
        separator = close + 1;
    }
    else if ( separator != string::npos )
    {
        if ( addrPort.find ( ':', separator + 1 ) != string::npos )
            THROW_EXCEPTION ( "addrPort=%s", ERROR_INVALID_ADDR_PORT, addrPort );
        addr = addrPort.substr ( 0, separator );
    }

    const string service = separator == string::npos ? addrPort : addrPort.substr ( separator + 1 );
    if ( service.empty() || service.find_first_not_of ( "0123456789" ) != string::npos
         || !( stringstream ( service ) >> port ) )
        THROW_EXCEPTION ( "addrPort=%s", ERROR_INVALID_ADDR_PORT, addrPort );

    isV4 = addr.find ( ':' ) == string::npos;
}

IpAddrPort::IpAddrPort ( const sockaddr *sa )
    : addr ( getAddrFromSockAddr ( sa ) )
    , port ( getPortFromSockAddr ( sa ) )
    , isV4 ( addr.find ( ':' ) == string::npos ) {}

/*void IpAddrPort::invalidate() const
{
    Serializable::invalidate();
    _addrInfo.reset();
}*/

const shared_ptr<addrinfo>& IpAddrPort::getAddrInfo() const
{
    if ( !_addrInfo )
    {
        if ( isV4 && !addr.empty() )
        {
            try
            {
                _addrInfo = ::getAddrInfo ( addr, port, true );
            }
            catch ( const WinException& )
            {
                // Preserve IPv4 preference for existing hostnames and allow AAAA-only hosts.
                _addrInfo = ::getAddrInfo ( addr, port, false );
            }
        }
        else
            _addrInfo = ::getAddrInfo ( addr, port, isV4 );
    }
    return _addrInfo;
}
