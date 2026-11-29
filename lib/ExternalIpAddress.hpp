#pragma once

#include "HttpsRequest.hpp"
#include "Timer.hpp"

#include <string>
#include <vector>


class ExternalIpAddress : private Timer::Owner
{
public:

    struct Owner
    {
        virtual void externalIpAddressesUpdated() = 0;
    };

    Owner *owner = 0;
    std::string ipv4, ipv6;

    ExternalIpAddress ( Owner *owner ) : owner ( owner ) {}

    void start();
    void stop();

    bool checkingIPv4() const { return _ipv4Request.pending(); }
    bool checkingIPv6() const { return _ipv6Request.pending(); }

private:

    HttpsRequest _ipv4Request, _ipv6Request;
    TimerPtr _timer;

    void timerExpired ( Timer *timer ) override;
};

std::vector<std::string> getInternalIpAddresses();
