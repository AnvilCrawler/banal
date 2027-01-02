#pragma once
// banal/rpc/JsonRpc.hpp — JSON-RPC 2.0 framing (spec 11).
//
// Minimal, spec-compliant 2.0 handling: request parsing, id echo, result/error
// envelopes, batch arrays, and the three standard error codes (parse error,
// invalid request, method not found, invalid params, internal error). The
// server maps a command's CommandResult into the JSON-RPC result directly (a
// failed command becomes a JSON-RPC error); transport/auth problems become
// JSON-RPC error objects.
#include <banal/core/Json.hpp>

#include <string>
#include <vector>

namespace banal::rpc {

class JsonRpc {
public:
    // Standard error codes (spec 2.0 section 1.3.5).
    enum class Code {
        ParseError = -32700,
        InvalidRequest = -32600,
        MethodNotFound = -32601,
        InvalidParams = -32602,
        InternalError = -32603,
    };

    // Parse a request body (single object or batch array). Returns false on a
    // parse error or an empty/invalid batch; `out` holds the parsed requests.
    static bool Parse(const std::string& body, std::vector<banal::Json>& out,
                      std::string& error);

    // Build a success result envelope.
    static banal::Json Result(banal::Json id, banal::Json data);
    // Build an error envelope with a standard code + message.
    static banal::Json Error(banal::Json id, Code code, const std::string& message);

    // Serialize a response (single object or batch array) to a string.
    static std::string Serialize(const banal::Json& response);
};

} // namespace banal::rpc
