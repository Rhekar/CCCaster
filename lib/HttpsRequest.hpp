#pragma once

#include <memory>
#include <string>

class HttpsRequest
{
public:

    struct Response
    {
        int status = 0;
        std::string body;
    };

    static Response get ( const std::string& url, int timeout );

    bool start ( const std::string& url, int timeout );
    bool pending() const { return bool ( _work ); }
    bool ready() const;
    Response take();
    void reset() { _work.reset(); }

private:

    struct Work;
    std::shared_ptr<Work> _work;
};
