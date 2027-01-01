#include <banal/core/Json.hpp>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <limits>
#include <sstream>

namespace banal {

namespace {

class Parser {
public:
    explicit Parser(const std::string& text) : m_text(text) {}

    Json parse() {
        skipWs();
        Json v = parseValue();
        skipWs();
        if (m_pos != m_text.size()) fail("trailing characters");
        return v;
    }

private:
    [[noreturn]] void fail(const std::string& msg) {
        throw std::runtime_error("JSON parse error at " + std::to_string(m_pos) + ": " + msg);
    }
    char peek() const { return m_pos < m_text.size() ? m_text[m_pos] : '\0'; }
    char get() { return m_pos < m_text.size() ? m_text[m_pos++] : '\0'; }
    void skipWs() {
        while (m_pos < m_text.size()) {
            char c = m_text[m_pos];
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') m_pos++;
            else break;
        }
    }

    Json parseValue() {
        skipWs();
        char c = peek();
        switch (c) {
            case '{': return parseObject();
            case '[': return parseArray();
            case '"': {
                std::string s = parseString();
                // Non-finite floats are serialized as quoted string tokens
                // (bare inf/NaN is not valid JSON); restore them here.
                if (s == "inf") return Json(std::numeric_limits<f64>::infinity());
                if (s == "-inf") return Json(-std::numeric_limits<f64>::infinity());
                if (s == "nan") return Json(std::numeric_limits<f64>::quiet_NaN());
                return Json(std::move(s));
            }
            case 't': case 'f': return parseBool();
            case 'n': return parseNull();
            default:
                if (c == '-' || std::isdigit(static_cast<unsigned char>(c)))
                    return parseNumber();
                fail("unexpected character");
        }
    }

    Json parseObject() {
        std::map<std::string, Json> obj;
        get(); // '{'
        skipWs();
        if (peek() == '}') { get(); return Json(std::move(obj)); }
        while (true) {
            skipWs();
            if (peek() != '"') fail("expected string key");
            std::string key = parseString();
            skipWs();
            if (get() != ':') fail("expected ':'");
            Json value = parseValue();
            obj[std::move(key)] = std::move(value);
            skipWs();
            char c = get();
            if (c == '}') break;
            if (c != ',') fail("expected ',' or '}'");
        }
        return Json(std::move(obj));
    }

    Json parseArray() {
        std::vector<Json> arr;
        get(); // '['
        skipWs();
        if (peek() == ']') { get(); return Json(std::move(arr)); }
        while (true) {
            Json value = parseValue();
            arr.push_back(std::move(value));
            skipWs();
            char c = get();
            if (c == ']') break;
            if (c != ',') fail("expected ',' or ']'");
        }
        return Json(std::move(arr));
    }

    std::string parseString() {
        if (get() != '"') fail("expected '\"'");
        std::string out;
        while (true) {
            if (m_pos >= m_text.size()) fail("unterminated string");
            char c = get();
            if (c == '"') break;
            if (c == '\\') {
                char e = get();
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        // Minimal BMP handling; sufficient for engine metadata.
                        std::string hex = m_text.substr(m_pos, 4);
                        m_pos += 4;
                        unsigned code = static_cast<unsigned>(std::stoul(hex, nullptr, 16));
                        out.push_back(static_cast<char>(code));
                        break;
                    }
                    default: fail("bad escape");
                }
            } else {
                out.push_back(c);
            }
        }
        return out;
    }

    Json parseNumber() {
        size_t start = m_pos;
        if (peek() == '-') get();
        while (std::isdigit(static_cast<unsigned char>(peek()))) get();
        bool isFloat = false;
        if (peek() == '.') { isFloat = true; get(); while (std::isdigit(static_cast<unsigned char>(peek()))) get(); }
        if (peek() == 'e' || peek() == 'E') {
            isFloat = true; get();
            if (peek() == '+' || peek() == '-') get();
            while (std::isdigit(static_cast<unsigned char>(peek()))) get();
        }
        std::string num = m_text.substr(start, m_pos - start);
        if (isFloat) return Json(std::stod(num));
        return Json(static_cast<i64>(std::stoll(num)));
    }

    Json parseBool() {
        if (m_text.compare(m_pos, 4, "true") == 0) { m_pos += 4; return Json(true); }
        if (m_text.compare(m_pos, 5, "false") == 0) { m_pos += 5; return Json(false); }
        fail("bad literal");
    }

    Json parseNull() {
        if (m_text.compare(m_pos, 4, "null") == 0) { m_pos += 4; return Json(nullptr); }
        fail("bad literal");
    }

    const std::string& m_text;
    size_t m_pos = 0;
};

void dumpString(const std::string& s, std::ostringstream& os) {
    os << '"';
    for (char c : s) {
        switch (c) {
            case '"': os << "\\\""; break;
            case '\\': os << "\\\\"; break;
            case '\n': os << "\\n"; break;
            case '\r': os << "\\r"; break;
            case '\t': os << "\\t"; break;
            default: os << c;
        }
    }
    os << '"';
}

void dumpValue(const Json& v, std::ostringstream& os) {
    switch (v.type()) {
        case Json::Type::Null: os << "null"; break;
        case Json::Type::Bool: os << (v.asBool() ? "true" : "false"); break;
        case Json::Type::Int: os << v.asInt(); break;
        case Json::Type::Float: {
            double d = v.asFloat();
            // JSON has no spelling for non-finite floats, so they are written
            // as quoted string tokens and restored by the parser.
            if (std::isnan(d)) os << "\"nan\"";
            else if (std::isinf(d)) os << (d < 0 ? "\"-inf\"" : "\"inf\"");
            else {
                std::ostringstream t; t.precision(9); t << d;
                // Keep a float a float: "1" would come back from parse() as an
                // integer, so a whole-number float would not round-trip its type.
                std::string num = t.str();
                if (num.find_first_of(".eEn") == std::string::npos) num += ".0";
                os << num;
            }
            break;
        }
        case Json::Type::String: {
            dumpString(v.asString(), os);
            break;
        }
        case Json::Type::Array: {
            os << '[';
            for (size_t i = 0; i < v.size(); ++i) {
                if (i) os << ',';
                dumpValue(v.asArray()[i], os);
            }
            os << ']';
            break;
        }
        case Json::Type::Object: {
            os << '{';
            bool first = true;
            for (const auto& [key, val] : v.asObject()) {
                if (!first) os << ',';
                first = false;
                // Keys go through the same escaper as string values; raw keys
                // with quotes or backslashes produced unparseable output.
                dumpString(key, os);
                os << ':';
                dumpValue(val, os);
            }
            os << '}';
            break;
        }
    }
}

} // namespace

Json Json::parse(const std::string& text) { return Parser(text).parse(); }

std::string Json::dump() const {
    std::ostringstream os;
    dumpValue(*this, os);
    return os.str();
}

} // namespace banal
