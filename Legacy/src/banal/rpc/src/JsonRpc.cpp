#include <banal/rpc/JsonRpc.hpp>

namespace banal::rpc {

bool JsonRpc::Parse(const std::string& body, std::vector<banal::Json>& out, std::string& error) {
    out.clear();
    if (body.empty()) {
        error = "empty request body";
        return false;
    }
    banal::Json doc;
    try {
        doc = banal::Json::parse(body);
    } catch (const std::exception& e) {
        error = std::string("parse error: ") + e.what();
        return false;
    }
    if (doc.isArray()) {
        if (doc.asArray().empty()) {
            error = "empty batch";
            return false;
        }
        for (const banal::Json& item : doc.asArray()) {
            if (!item.isObject()) {
                error = "batch element is not an object";
                return false;
            }
            out.push_back(item);
        }
        return true;
    }
    if (!doc.isObject()) {
        error = "request is not a JSON object";
        return false;
    }
    out.push_back(doc);
    return true;
}

banal::Json JsonRpc::Result(banal::Json id, banal::Json data) {
    banal::Json r;
    r.set("jsonrpc", banal::Json(std::string("2.0")));
    r.set("result", std::move(data));
    r.set("id", std::move(id));
    return r;
}

banal::Json JsonRpc::Error(banal::Json id, Code code, const std::string& message) {
    banal::Json e;
    e.set("message", banal::Json(std::move(message)));
    e.set("code", banal::Json(static_cast<i64>(code)));
    banal::Json rpc;
    rpc.set("jsonrpc", banal::Json(std::string("2.0")));
    rpc.set("error", std::move(e));
    rpc.set("id", std::move(id));
    return rpc;
}

std::string JsonRpc::Serialize(const banal::Json& response) {
    return response.dump();
}

} // namespace banal::rpc
