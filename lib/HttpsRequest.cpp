#include "HttpsRequest.hpp"

#include <windows.h>
#include <winhttp.h>

#include <atomic>

using namespace std;


HttpsRequest::Response HttpsRequest::get ( const string& url, int timeout )
{
    const int size = MultiByteToWideChar ( CP_UTF8, MB_ERR_INVALID_CHARS, url.c_str(), -1, nullptr, 0 );
    if ( !size )
        return {};
    wstring wideUrl ( size, L'\0' );
    MultiByteToWideChar ( CP_UTF8, MB_ERR_INVALID_CHARS, url.c_str(), -1, &wideUrl[0], size );

    URL_COMPONENTS parts = {};
    parts.dwStructSize = sizeof ( parts );
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD ( -1 );
    if ( !WinHttpCrackUrl ( wideUrl.c_str(), 0, ICU_REJECT_USERPWD, &parts )
         || parts.nScheme != INTERNET_SCHEME_HTTPS || !parts.dwHostNameLength )
        return {};

    const wstring host ( parts.lpszHostName, parts.dwHostNameLength );
    wstring resource = parts.dwUrlPathLength ? wstring ( parts.lpszUrlPath, parts.dwUrlPathLength ) : L"/";
    if ( parts.dwExtraInfoLength )
        resource.append ( parts.lpszExtraInfo, parts.dwExtraInfoLength );

    using Handle = unique_ptr<void, decltype ( &WinHttpCloseHandle )>;
    Handle session ( WinHttpOpen ( L"CCCaster", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0 ), WinHttpCloseHandle );
    if ( !session || !WinHttpSetTimeouts ( session.get(), timeout, timeout, timeout, timeout ) )
        return {};

    Handle connection ( WinHttpConnect ( session.get(), host.c_str(), parts.nPort, 0 ), WinHttpCloseHandle );
    if ( !connection )
        return {};

    Handle request ( WinHttpOpenRequest ( connection.get(), L"GET", resource.c_str(), nullptr,
                                         WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         WINHTTP_FLAG_SECURE ), WinHttpCloseHandle );
    DWORD disabled = WINHTTP_DISABLE_REDIRECTS;
    if ( !request
         || !WinHttpSetOption ( request.get(), WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof ( disabled ) )
         || !WinHttpSendRequest ( request.get(), WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                  WINHTTP_NO_REQUEST_DATA, 0, 0, 0 )
         || !WinHttpReceiveResponse ( request.get(), nullptr ) )
        return {};

    DWORD status = 0, statusSize = sizeof ( status );
    if ( !WinHttpQueryHeaders ( request.get(), WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX )
         || ( status >= 300 && status < 400 ) )
        return {};

    Response response;
    response.status = status;
    char buffer[4096];
    DWORD bytes = 0;
    do
    {
        if ( !WinHttpReadData ( request.get(), buffer, sizeof ( buffer ), &bytes )
             || response.body.size() + bytes > 65536 )
            return {};
        response.body.append ( buffer, bytes );
    } while ( bytes );
    return response;
}


struct HttpsRequest::Work
{
    string url;
    int timeout = 0;
    Response response;
    atomic<bool> ready { false };

    static DWORD WINAPI run ( void *context )
    {
        unique_ptr<shared_ptr<Work>> work ( static_cast<shared_ptr<Work> *> ( context ) );
        try
        {
            ( *work )->response = get ( ( *work )->url, ( *work )->timeout );
        }
        catch ( const exception& )
        {
            // Treat local allocation failures as a failed registry request.
        }
        ( *work )->ready.store ( true, memory_order_release );
        return 0;
    }
};


bool HttpsRequest::start ( const string& url, int timeout )
{
    reset();
    auto work = make_shared<Work>();
    work->url = url;
    work->timeout = timeout;
    // The queued job owns its data, even if the caller stops polling.
    auto *context = new shared_ptr<Work> ( work );
    if ( !QueueUserWorkItem ( Work::run, context, WT_EXECUTELONGFUNCTION ) )
    {
        delete context;
        return false;
    }
    _work = move ( work );
    return true;
}

bool HttpsRequest::ready() const
{
    return _work && _work->ready.load ( memory_order_acquire );
}

HttpsRequest::Response HttpsRequest::take()
{
    auto work = move ( _work );
    return move ( work->response );
}
