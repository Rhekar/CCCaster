#ifndef RELEASE

#include "Test.Socket.hpp"
#include "TcpSocket.hpp"
#include "Exceptions.hpp"


TEST ( IpAddrPort, BracketedIPv6RoundTrips )
{
    const IpAddrPort endpoint ( "[fe80::%12]:12345" );
    EXPECT_EQ ( std::make_tuple ( std::string ( "fe80::%12" ), 12345, false,
                                  std::string ( "[fe80::%12]:12345" ) ),
                std::make_tuple ( endpoint.addr, endpoint.port, endpoint.isV4, endpoint.str() ) );
}

TEST ( IpAddrPort, UnbracketedIPv6IsRejected )
{
    EXPECT_THROW ( IpAddrPort ( "::1:12345" ), Exception );
}

TEST_CONNECT                ( TcpSocket, Connect, "127.0.0.1", 0, 0, 0, 1000 )

TEST_CONNECT                ( TcpSocket, ConnectIPv6, "::1", 0, 0, 0, 1000 )

TEST_TIMEOUT                ( TcpSocket, 0, 0, 0, 1000 )

TEST_DISCONNECT_CLIENT      ( TcpSocket, 0, 0, 0, 1000 )

TEST_DISCONNECT_ACCEPTED    ( TcpSocket, 0, 0, 0, 1000 )

TEST_SEND                   ( TcpSocket, 0, 0, 0, 1000 )

TEST_SEND_WITHOUT_SERVER    ( TcpSocket, 0, 0, 0, 1000 )

TEST_SEND_PARTIAL           ( TcpSocket )

#endif // NOT RELEASE
