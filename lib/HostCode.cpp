#include "HostCode.hpp"
#include "Logger.hpp"
#include "TimerManager.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include "Exceptions.hpp"

#include <fstream>
#include <cstring>
#include <sstream>
#include <cctype>
#include <algorithm>

using namespace std;


namespace HostCode
{

static const string Prefix = "cccaster:";

static string joinedCodeStr, siteTokenStr;
static IpAddrPort fallbackAddress;

void setSiteToken ( const string& token ) { siteTokenStr = token; }
const string& siteToken() { return siteTokenStr; }

void registerLinks ( const string& exePath )
{
    const string cmd = "\"" + exePath + "\" \"%1\"";
    HKEY key = 0;
    char cur[4096] = { 0 };
    DWORD len = sizeof ( cur ) - 1;
    if ( RegOpenKeyExA ( HKEY_CURRENT_USER, "Software\\Classes\\cccaster\\shell\\open\\command", 0, KEY_READ, &key ) == ERROR_SUCCESS )
    {
        const bool same = RegQueryValueExA ( key, 0, 0, 0, ( BYTE * ) cur, &len ) == ERROR_SUCCESS && cmd == cur;
        RegCloseKey ( key );
        if ( same )
            return;
    }
    const auto set = [] ( const char *path, const char *name, const string& value ) {
        HKEY k = 0;
        if ( RegCreateKeyExA ( HKEY_CURRENT_USER, path, 0, 0, 0, KEY_WRITE, 0, &k, 0 ) != ERROR_SUCCESS )
            return false;
        const bool ok = RegSetValueExA ( k, name, 0, REG_SZ, ( const BYTE * ) value.c_str(), value.size() + 1 ) == ERROR_SUCCESS;
        RegCloseKey ( k );
        return ok;
    };
    const bool ok = set ( "Software\\Classes\\cccaster", 0, "URL:cccaster Protocol" )
                    && set ( "Software\\Classes\\cccaster", "URL Protocol", "" )
                    && set ( "Software\\Classes\\cccaster\\shell\\open\\command", 0, cmd );
    LOG ( "cccaster: links %s", ok ? "registered to this exe" : "could not be registered" );
}

Link parseLink ( const string& text, string& value )
{
    string s = trimmed ( text );
    while ( ! s.empty() && s.back() == '/' )
        s.pop_back();
    value.clear();

    const auto after = [&] ( const char *head ) -> const char * {
        const size_t n = strlen ( head );
        return s.compare ( 0, n, head ) == 0 ? s.c_str() + n : 0;
    };

    const char *rest;
    if ( ( rest = after ( "join/" ) ) || ( rest = after ( "watch/" ) ) || ( rest = after ( "spectate/" ) ) )
    {
        value = normalize ( rest );
        if ( value.empty() || strlen ( rest ) != value.size() )
        {
            value.clear();
            return Link::None;
        }
        return s[0] == 'j' ? Link::Join : Link::Spectate;
    }
    if ( ( rest = after ( "host/" ) ) )
    {
        string tok = rest;
        if ( tok.size() != 32 || tok.find_first_not_of ( "0123456789abcdef" ) != string::npos )
            return Link::None;
        value = tok;
        return Link::Host;
    }
    return Link::None;
}

// Letters without I and O; digits without 0 and 1 (nothing that reads as another symbol)
static bool isCodeLetter ( char c ) { return c >= 'A' && c <= 'Z' && c != 'I' && c != 'O'; }
static bool isCodeDigit ( char c ) { return c >= '2' && c <= '9'; }

string normalize ( const string& text )
{
    string s = trimmed ( text );

    if ( s.size() > Prefix.size() && upperCase ( s.substr ( 0, Prefix.size() ) ) == upperCase ( Prefix ) )
        s = s.substr ( Prefix.size() );

    if ( s.size() != 4 )
        return "";

    s = upperCase ( s );

    if ( ! isCodeLetter ( s[0] ) )
        return "";

    for ( size_t i = 1; i < 4; ++i )
        if ( ! isCodeLetter ( s[i] ) && ! isCodeDigit ( s[i] ) )
            return "";

    return s;
}

string maskAddress ( const string& addrPort, const string& code )
{
    const string label = "<" + ( code.empty() ? string ( "code" ) : code ) + ">";
    const size_t i = addrPort.find_last_of ( ':' );
    const size_t b = addrPort.find ( ']' );

    // "ip:port" or "[v6]:port" keeps the port; anything else is replaced whole
    if ( i != string::npos && ( b == string::npos || b < i ) && addrPort.find ( ':' ) == i )
        return label + addrPort.substr ( i );
    if ( b != string::npos && i == b + 1 )
        return label + addrPort.substr ( i );
    return label;
}

// Read a JSON string value starting at the opening quote; returns the position after the closing quote
static size_t readJsonString ( const string& json, size_t i, string& out )
{
    out.clear();
    for ( ++i; i < json.size(); ++i )
    {
        if ( json[i] == '"' )
            return i + 1;
        if ( json[i] == '\\' && i + 1 < json.size() )
        {
            ++i;
            switch ( json[i] )
            {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'u': i += 4; out += '?'; break;
                default: out += json[i]; break;
            }
            continue;
        }
        out += json[i];
    }
    return string::npos;
}

bool parseReply ( const string& json, Reply& reply )
{
    reply = Reply();

    size_t i = json.find ( '{' );
    if ( i == string::npos )
        return false;

    for ( ++i; i < json.size(); )
    {
        while ( i < json.size() && ( isspace ( ( unsigned char ) json[i] ) || json[i] == ',' ) )
            ++i;
        if ( i >= json.size() || json[i] == '}' )
            return true;
        if ( json[i] != '"' )
            return false;

        string key, str;
        i = readJsonString ( json, i, key );
        if ( i == string::npos )
            return false;
        while ( i < json.size() && ( isspace ( ( unsigned char ) json[i] ) || json[i] == ':' ) )
            ++i;
        if ( i >= json.size() )
            return false;

        if ( json[i] == '"' )
        {
            i = readJsonString ( json, i, str );
            if ( i == string::npos )
                return false;
        }
        else
        {
            const size_t j = json.find_first_of ( ",}", i );
            if ( j == string::npos )
                return false;
            str = trimmed ( json.substr ( i, j - i ) );
            i = j;
        }

        if ( key == "code" ) reply.code = str;
        else if ( key == "secret" ) reply.secret = str;
        else if ( key == "proto" ) reply.proto = str;
        else if ( key == "addr" ) reply.addr = str;
        else if ( key == "addr6" ) reply.addr6 = str;
        else if ( key == "error" ) reply.error = str;
        else if ( key == "ttl" ) reply.ttl = atoi ( str.c_str() );
        else if ( key == "retryAfterMs" ) reply.retryAfterMs = ( uint32_t ) strtoul ( str.c_str(), 0, 10 );
    }

    return false;
}

string registryUrlFrom ( const string& fileContents, RegistryEndpoint endpoint )
{
    stringstream ss ( fileContents );
    string line;
    unsigned entriesToSkip = static_cast<unsigned> ( endpoint );
    while ( getline ( ss, line ) )
    {
        line = trimmed ( line );
        if ( line.empty() || line[0] == '#' )
            continue;
        if ( entriesToSkip )
        {
            --entriesToSkip;
            continue;
        }
        if ( line.find ( "://" ) == string::npos )
            return "https://" + line;
        return line.compare ( 0, 8, "https://" ) == 0 ? line : "";
    }
    return endpoint == RegistryEndpoint::Primary ? HOST_CODE_DEFAULT_URL : "";
}

string registryUrl ( RegistryEndpoint endpoint )
{
    ifstream in ( CODE_LIST );
    if ( !in.good() )
        return endpoint == RegistryEndpoint::Primary ? HOST_CODE_DEFAULT_URL : "";
    stringstream ss;
    ss << in.rdbuf();
    return registryUrlFrom ( ss.str(), endpoint );
}

string urlEncode ( const string& str )
{
    static const char *hex = "0123456789ABCDEF";
    string out;
    for ( unsigned char c : str )
    {
        if ( isalnum ( c ) || c == '-' || c == '_' || c == '.' || c == '~' )
            out += ( char ) c;
        else
            out += { '%', hex[c >> 4], hex[c & 15] };
    }
    return out;
}

static string withQuery ( const string& url, const string& query )
{
    return url + ( url.find ( '?' ) == string::npos ? "?" : "&" ) + query;
}

const string& joinedCode() { return joinedCodeStr; }

void clearJoinedCode()
{
    joinedCodeStr.clear();
    fallbackAddress.clear();
}

const IpAddrPort& ipv4Fallback() { return fallbackAddress; }

static IpAddrPort parseEndpoint ( const string& text )
{
    try
    {
        IpAddrPort endpoint ( text );
        if ( endpoint.addr.empty() || !endpoint.port )
            return {};
        if ( !endpoint.isV4 )
        {
            IN6_ADDR bytes = {};
            char canonical[INET6_ADDRSTRLEN];
            if ( InetPtonA ( AF_INET6, endpoint.addr.c_str(), &bytes ) != 1
                 || IN6_IS_ADDR_V4MAPPED ( &bytes )
                 || !InetNtopA ( AF_INET6, &bytes, canonical, sizeof ( canonical ) ) )
                return {};
            return IpAddrPort ( canonical, endpoint.port );
        }
        return endpoint;
    }
    catch ( const Exception& )
    {
        return {};
    }
}

IpAddrPort preferredEndpoint ( const Reply& reply, IpAddrPort& fallback )
{
    fallback.clear();
    const IpAddrPort primary = parseEndpoint ( reply.addr );
    const IpAddrPort ipv6 = parseEndpoint ( reply.addr6 );
    if ( ipv6.empty() || ipv6.isV4 )
        return primary;

    if ( primary.isV4 && !primary.empty() )
        fallback = primary;
    return ipv6;
}


bool resolve ( const string& codeText, IpAddrPort& address, string& error )
{
    const string code = normalize ( codeText );
    clearJoinedCode();

    if ( code.empty() )
    {
        error = "Not a code";
        return false;
    }

    LOG ( "Looking up code %s", code );

    const string url = registryUrl();
    if ( url.empty() )
    {
        error = "Host-code registry URLs must use HTTPS";
        return false;
    }

    const auto response = HttpsRequest::get ( withQuery ( url, "action=resolve&code=" + urlEncode ( code ) ),
                                               HOST_CODE_HTTP_TIMEOUT );
    Reply reply;
    const bool parsed = response.status && parseReply ( response.body, reply );

    if ( ! parsed )
    {
        error = "Can't reach the code server (codes are down; <ip>:<port> still works)";
        LOG ( "Code %s: registry unreachable (status=%d)", code, response.status );
        return false;
    }

    if ( response.status == 429 || reply.error == "throttled" )
    {
        const unsigned secs = ( reply.retryAfterMs + 999 ) / 1000;
        error = format ( "Too many code lookups, try again in %u second%s", secs, ( secs == 1 ? "" : "s" ) );
        LOG ( "Code %s: throttled", code );
        return false;
    }

    if ( response.status != 200 || reply.proto != "cc" )
    {
        error = format ( "No one is hosting with code %s", code );
        LOG ( "Code %s: not found (status=%d)", code, response.status );
        return false;
    }

    const IpAddrPort resolved = preferredEndpoint ( reply, fallbackAddress );

    if ( resolved.addr.empty() || resolved.port == 0 )
    {
        error = format ( "No one is hosting with code %s", code );
        LOG ( "Code %s: bad address in reply", code );
        return false;
    }

    // From here on the address never reaches the log or the UI
    const string label = "<" + code + ">";
    Logger::get().redact ( resolved.addr, label );
    if ( !fallbackAddress.empty() )
        Logger::get().redact ( fallbackAddress.addr, label );
    address = resolved;
    joinedCodeStr = code;

    LOG ( "Code %s -> %s", code, maskAddress ( address.str(), code ) );
    return true;
}

} // namespace HostCode


void HostCodeKeeper::start ( uint16_t port )
{
    _url = HostCode::registryUrl();
    _ipv6Url = HostCode::registryUrl ( HostCode::RegistryEndpoint::IPv6 );
    _ipv4Url = HostCode::registryUrl ( HostCode::RegistryEndpoint::IPv4 );
    _port = port;
    _code.clear();
    _secret.clear();
    _stopped = false;
    _down = false;
    _failures = 0;

    if ( ! _timer )
        _timer.reset ( new Timer ( this ) );

    create();
}

void HostCodeKeeper::create()
{
    LOG ( "Registering a code (port %u)", _port );
    // (a website's token goes with every create: the registry names the code once, a later create stays unnamed)
    request ( format ( "action=host&proto=cc&port=%u", _port )
              + ( HostCode::siteToken().empty() ? "" : "&tok=" + HostCode::urlEncode ( HostCode::siteToken() ) ) );
}

void HostCodeKeeper::request ( const string& query )
{
    if ( _url.empty() )
    {
        failed ( "registry URL must use HTTPS" );
        return;
    }

    if ( !_request.start ( HostCode::withQuery ( _url, query ), HOST_CODE_HTTP_TIMEOUT ) )
    {
        failed ( "could not start registry request" );
        return;
    }
    retryLater ( 50 );
}

void HostCodeKeeper::retryLater ( uint32_t ms )
{
    if ( _timer )
        _timer->start ( ms );
}

// The code is gone (or never came): tell the owner, then keep asking for a new one in the background
void HostCodeKeeper::lose()
{
    const bool hadCode = ! _code.empty();
    const bool wasDown = _down;

    _code.clear();
    _secret.clear();
    _down = true;

    if ( owner && ( hadCode || ! wasDown ) )
        owner->hostCodeLost ( this );
}

void HostCodeKeeper::failed ( const char *why )
{
    if ( _stopped )
        return;

    ++_failures;
    const uint32_t backoff = ( uint32_t ) min<uint64_t> ( ( uint64_t ) HOST_CODE_RETRY_MS << min<uint32_t> ( _failures - 1, 8 ),
                                                          HOST_CODE_MAX_RETRY_MS );

    if ( ! _code.empty() )
    {
        // A keep-alive failed. While the code can still be alive on the registry, keep it and retry soon; once the
        // code's lifetime has passed without a keep-alive, the registry has dropped it: don't show a dead code.
        const uint64_t since = TimerManager::get().getNow ( true ) - _lastOk;
        if ( since + HOST_CODE_RETRY_MS < _ttlMs )
        {
            LOG ( "Code keep-alive failed (%s), retrying", why );
            retryLater ( HOST_CODE_RETRY_MS );
            return;
        }
        LOG ( "Code keep-alive failed (%s) for longer than the code lives; getting a new code", why );
        lose();
        retryLater ( HOST_CODE_RETRY_MS );
        return;
    }

    LOG ( "No code (%s), retrying in %u ms", why, backoff );
    lose();
    retryLater ( backoff );
}

void HostCodeKeeper::received ( const HttpsRequest::Response& response )
{
    const int status = response.status;
    if ( !status )
    {
        failed ( "HTTPS request failed" );
        return;
    }

    HostCode::Reply reply;
    const bool parsed = HostCode::parseReply ( response.body, reply );

    if ( status == 200 && parsed && HostCode::isCode ( reply.code ) )
    {
        const string code = HostCode::normalize ( reply.code );
        const bool isNew = ( code != _code );

        if ( ! reply.secret.empty() )
            _secret = reply.secret;
        if ( reply.ttl > 0 )
            _ttlMs = ( uint32_t ) reply.ttl * 1000;

        _code = code;
        _down = false;
        _failures = 0;
        _lastOk = TimerManager::get().getNow ( true );

        const auto registerAddress = [&] ( HttpsRequest& request, const string& url, const char* action ) {
            if ( url.empty() || _secret.empty() || ( request.pending() && !request.ready() ) )
                return;

            const string query = string ( "action=" ) + action + "&code=" + HostCode::urlEncode ( _code )
                                 + "&secret=" + HostCode::urlEncode ( _secret );
            request.start ( HostCode::withQuery ( url, query ), HOST_CODE_HTTP_TIMEOUT );
        };
        registerAddress ( _ipv6Registration, _ipv6Url, "address6" );
        registerAddress ( _ipv4Registration, _ipv4Url, "address4" );

        retryLater ( min<uint32_t> ( HOST_CODE_KEEPALIVE_MS, _ttlMs / 3 ) );

        if ( isNew )
        {
            LOG ( "Code: %s", _code );
            if ( owner )
                owner->hostCodeReady ( this, _code );
        }
        return;
    }

    LOG ( "Code registry answered %d '%s'", status, reply.error );

    if ( ! _code.empty() && status == 403 )
    {
        // The registry forgot our code (it restarted, or our keep-alives were lost for too long): get a new one,
        // and never show the dead code meanwhile
        LOG ( "Code %s is gone from the registry; getting a new code", _code );
        lose();
        _failures = 0;
        retryLater ( HOST_CODE_RETRY_MS );
        return;
    }

    failed ( parsed ? "refused" : "bad reply" );
}

void HostCodeKeeper::timerExpired ( Timer *timer )
{
    if ( _stopped )
        return;

    if ( _request.pending() )
    {
        if ( _request.ready() )
            received ( _request.take() );
        else
            retryLater ( 50 );
        return;
    }

    if ( _code.empty() )
    {
        create();
        return;
    }

    request ( format ( "action=host&proto=cc&code=%s&secret=%s&st=%s",
                       HostCode::urlEncode ( _code ), HostCode::urlEncode ( _secret ), _inMatch ? "m" : "w" ) );
}

void HostCodeKeeper::stop()
{
    if ( _stopped )
        return;
    _stopped = true;

    _timer.reset();
    _request.reset();
    _ipv6Registration.reset();
    _ipv4Registration.reset();

    if ( ! _code.empty() && ! _secret.empty() )
    {
        LOG ( "Ending code %s", _code );
        HttpsRequest::get ( HostCode::withQuery ( _url, "action=end&code=" + HostCode::urlEncode ( _code )
                                + "&secret=" + HostCode::urlEncode ( _secret ) ), 500 );
    }

    _code.clear();
    _secret.clear();
    _down = false;
}
