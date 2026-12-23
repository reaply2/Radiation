#pragma once
// Lines of text between two programs of the same user on one computer: a named
// pipe on Windows, a socket file elsewhere. Other users cannot open it.
#include "core/result.h"

#include <memory>
#include <string>
#include <string_view>

namespace spline {

class LocalConnection {
public:
    virtual ~LocalConnection() = default;
    // Waits for data. 0 when the other side is gone or after close().
    virtual long read(char* buffer, unsigned size) = 0;
    virtual bool write(std::string_view data) = 0; // all of it. May run beside read()
    virtual void close() = 0;                      // from any thread. Ends a waiting read()
};

class LocalServer {
public:
    virtual ~LocalServer() = default;
    // Waits for the next program. Null after stop().
    virtual std::unique_ptr<LocalConnection> accept() = 0;
    virtual void stop() = 0; // from any thread
};

// Names are per user. A name that is in use fails with ErrorCode::conflict.
Result<std::unique_ptr<LocalServer>> listen_locally(const std::string& name);
// ErrorCode::not_found when nobody listens.
Result<std::unique_ptr<LocalConnection>> connect_locally(const std::string& name);

} // namespace spline
