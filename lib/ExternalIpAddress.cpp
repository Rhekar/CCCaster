#include "ExternalIpAddress.hpp"
#include "StringUtils.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

using namespace std;


static string parseAddress ( const HttpsRequest::Response& response, int family )
{
    if ( response.status != 200 )
        return "";

    const string address = trimmed ( response.body );
    IN6_ADDR parsed = {};
    char canonical[INET6_ADDRSTRLEN] = {};
    if ( inet_pton ( family, address.c_str(), &parsed ) != 1
         || ( family == AF_INET6 && IN6_IS_ADDR_V4MAPPED ( &parsed ) )
         || !inet_ntop ( family, &parsed, canonical, sizeof ( canonical ) ) )
        return "";
    return canonical;
}

void ExternalIpAddress::start()
{
    stop();
    ipv4.clear();
    ipv6.clear();

    _ipv4Request.start ( "https://api.ipify.org/", 3000 );
    _ipv6Request.start ( "https://api6.ipify.org/", 3000 );

    if ( checkingIPv4() || checkingIPv6() )
    {
        _timer.reset ( new Timer ( this ) );
        _timer->start ( 50 );
    }
}

void ExternalIpAddress::timerExpired ( Timer *timer )
{
    const bool ipv4Ready = _ipv4Request.ready();
    const bool ipv6Ready = _ipv6Request.ready();
    if ( ipv4Ready )
        ipv4 = parseAddress ( _ipv4Request.take(), AF_INET );
    if ( ipv6Ready )
        ipv6 = parseAddress ( _ipv6Request.take(), AF_INET6 );

    if ( checkingIPv4() || checkingIPv6() )
        timer->start ( 50 );
    else
        _timer.reset();

    if ( owner && ( ipv4Ready || ipv6Ready ) )
        owner->externalIpAddressesUpdated();
}

void ExternalIpAddress::stop()
{
    _timer.reset();
    _ipv4Request.reset();
    _ipv6Request.reset();
}

std::vector<std::string> getInternalIpAddresses() {

    // this is just a system call, i can do it here. above is not done this way, bc threading, http delay, me not wanting to cause a stall on melty start
    WSADATA wsaData;
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) != 0) {
        return std::vector<std::string>({"Failed to get Internal IP"});
    }

    char hostname[256];
    if (gethostname(hostname, sizeof(hostname)) == SOCKET_ERROR) {
        WSACleanup();
        return std::vector<std::string>({"Failed to get Internal IP"});
    }

    addrinfo hints = {};
    hints.ai_family = AF_INET; // IPv4
    hints.ai_socktype = SOCK_STREAM;

    addrinfo* addrResult = nullptr;
    if (getaddrinfo(hostname, nullptr, &hints, &addrResult) != 0) {
        WSACleanup();
        return std::vector<std::string>({"Failed to get Internal IP"});
    }

    std::vector<std::string> res;
    for (addrinfo* ptr = addrResult; ptr != nullptr; ptr = ptr->ai_next) {
        sockaddr_in* sockaddr_ipv4 = reinterpret_cast<sockaddr_in*>(ptr->ai_addr);
        char ipStr[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &(sockaddr_ipv4->sin_addr), ipStr, sizeof(ipStr));
        res.push_back(std::string(ipStr));
    }

    freeaddrinfo(addrResult);
    WSACleanup();

    return res;
}

