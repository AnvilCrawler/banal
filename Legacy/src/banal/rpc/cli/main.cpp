// banalctl — command-line front-end to the banal agent-control JSON-RPC server
// (spec 09 / M9). Usage:
//
//   banalctl <method> [json-params] [--port N] [--token T]
//   banalctl --help
//
// Prints the JSON-RPC result (pretty) to stdout. Exits non-zero on error.
#include <banal/rpc/Client.hpp>

#include <cstdlib>
#include <iostream>
#include <string>

using namespace banal::rpc;

namespace {

void PrintUsage(const char* argv0) {
    std::cout <<
        "banalctl — banal agent-control CLI\n"
        "Usage:\n"
        "  " << argv0 << " <method> [json-params] [--port N] [--token T]\n"
        "  " << argv0 << " --help\n"
        "Examples:\n"
        "  " << argv0 << " server.info\n"
        "  " << argv0 << " entity.create \"{\\\"name\\\":\\\"Player\\\"}\"\n"
        "  " << argv0 << " play.start --port 8888 --token secret\n";
}

// Pretty-print a JSON value: objects/arrays are indented, scalars are inline.
std::string Pretty(const banal::Json& j, int depth) {
    const std::string pad(depth * 2, ' ');
    const std::string pad2((depth + 1) * 2, ' ');
    if (j.isObject()) {
        if (j.asObject().empty()) {
            return "{}";
        }
        std::string out = "{\n";
        bool first = true;
        for (const auto& [key, value] : j.asObject()) {
            out += (first ? "" : ",\n") + pad + "\"" + key + "\": " + Pretty(value, depth + 1);
            first = false;
        }
        return out + "\n" + pad + "}";
    }
    if (j.isArray()) {
        if (j.asArray().empty()) {
            return "[]";
        }
        std::string out = "[\n";
        for (size_t i = 0; i < j.asArray().size(); ++i) {
            out += (i == 0 ? "" : ",\n") + pad2 + Pretty(j.asArray()[i], depth + 1);
        }
        return out + "\n" + pad + "]";
    }
    if (j.isString()) {
        return "\"" + j.asString() + "\"";
    }
    if (j.isBool()) {
        return j.asBool() ? "true" : "false";
    }
    if (j.isNumber()) {
        if (j.isInt()) {
            return std::to_string(j.asInt());
        }
        return std::to_string(j.asFloat());
    }
    return "null";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || std::string(argv[1]) == "--help" || std::string(argv[1]) == "-h") {
        PrintUsage(argv[0]);
        return argc < 2 ? 1 : 0;
    }

    std::string method = argv[1];
    banal::Json params = banal::Json();
    int port = 8888;
    std::string token;

    // Parse the remaining args: a bare JSON object is the params; --port and
    // --token are options.
    std::string jsonParams;
    for (int i = 2; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--port" && i + 1 < argc) {
            port = std::atoi(argv[++i]);
        } else if (arg == "--token" && i + 1 < argc) {
            token = argv[++i];
        } else if (arg.rfind("--", 0) == 0) {
            std::cerr << "banalctl: unknown option " << arg << "\n";
            return 2;
        } else if (jsonParams.empty()) {
            jsonParams = arg;
        } else {
            std::cerr << "banalctl: unexpected argument " << arg << "\n";
            return 2;
        }
    }
    if (!jsonParams.empty()) {
        try {
            params = banal::Json::parse(jsonParams);
        } catch (const std::exception& e) {
            std::cerr << "banalctl: invalid JSON params: " << e.what() << "\n";
            return 2;
        }
    }

    // Fall back to the BANAL_RPC_TOKEN env var when no --token was given.
    if (token.empty()) {
        const char* env = std::getenv("BANAL_RPC_TOKEN");
        if (env != nullptr) {
            token = env;
        }
    }

    try {
        RpcClient client("127.0.0.1", port, token);
        banal::Json result = client.Call(method, params);
        std::cout << Pretty(result, 0) << "\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "banalctl: " << e.what() << "\n";
        return 1;
    }
}
