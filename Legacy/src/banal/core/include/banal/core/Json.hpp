#pragma once
// banal/core/Json.hpp — minimal, self-contained JSON value (parse + dump).
//
// Vendored as a single-file library (spec 02) so the core builds with only a
// C++20 compiler. Production may swap in nlohmann/json via FetchContent; the
// Reflection/Serialization layer only needs the Value interface below.
#include <banal/core/Base.hpp>
#include <string>
#include <vector>
#include <map>
#include <limits>
#include <memory>
#include <stdexcept>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <utility>

namespace banal {

class Json {
public:
    enum class Type { Null, Bool, Int, Float, String, Array, Object };

    Json() : m_type(Type::Null) {}
    Json(std::nullptr_t) : m_type(Type::Null) {}
    Json(bool b) : m_type(Type::Bool), m_bool(b) {}
    Json(i64 i) : m_type(Type::Int), m_int(i) {}
    Json(f64 f) : m_type(Type::Float), m_float(f) {}
    Json(const char* s) : m_type(Type::String), m_string(s) {}
    Json(std::string s) : m_type(Type::String), m_string(std::move(s)) {}
    Json(std::vector<Json> arr) : m_type(Type::Array), m_array(std::move(arr)) {}
    Json(std::map<std::string, Json> obj) : m_type(Type::Object), m_object(std::move(obj)) {}

    Type type() const { return m_type; }
    bool isNull() const { return m_type == Type::Null; }
    bool isBool() const { return m_type == Type::Bool; }
    bool isInt() const { return m_type == Type::Int; }
    bool isFloat() const { return m_type == Type::Float; }
    bool isNumber() const { return m_type == Type::Int || m_type == Type::Float; }
    bool isString() const { return m_type == Type::String; }
    bool isArray() const { return m_type == Type::Array; }
    bool isObject() const { return m_type == Type::Object; }

    bool asBool() const { return m_bool; }
    // JSON has one number type and C++ does not, so reading across the two kinds
    // is intentional: a hand-written scene file says "radius": 2 for a float, and
    // 1.0 dumped by an earlier build re-parses as an integer. Without the
    // coercion a whole-number float silently deserializes as zero.
    i64 asInt() const { return m_type == Type::Float ? static_cast<i64>(m_float) : m_int; }
    f64 asFloat() const {
        if (m_type == Type::Int) return static_cast<f64>(m_int);
        if (m_type == Type::String) {
            // Non-finite floats are written as the quoted tokens "inf",
            // "-inf" and "nan" (JSON has no spelling for them). Convert them
            // back here, at the point of use, so ordinary strings — entity
            // names included — keep their string type.
            if (m_string == "inf") return std::numeric_limits<f64>::infinity();
            if (m_string == "-inf") return -std::numeric_limits<f64>::infinity();
            if (m_string == "nan") return std::numeric_limits<f64>::quiet_NaN();
        }
        return m_float;
    }
    const std::string& asString() const { return m_string; }
    std::string& asString() { return m_string; }
    std::vector<Json>& asArray() { return m_array; }
    const std::vector<Json>& asArray() const { return m_array; }
    std::map<std::string, Json>& asObject() { return m_object; }
    const std::map<std::string, Json>& asObject() const { return m_object; }

    // Object helpers. set() promotes a Null value to Object so the default
    // constructor can be used as an empty builder.
    void set(std::string key, Json value) {
        if (m_type == Type::Null) m_type = Type::Object;
        m_object[std::move(key)] = std::move(value);
    }
    bool contains(const std::string& key) const { return m_object.find(key) != m_object.end(); }
    const Json& operator[](const std::string& key) const {
        auto it = m_object.find(key);
        if (it == m_object.end()) {
            static const Json null;
            return null;
        }
        return it->second;
    }
    Json& operator[](const std::string& key) { return m_object[key]; }

    void push_back(Json value) { m_array.push_back(std::move(value)); }
    size_t size() const {
        if (m_type == Type::Array) return m_array.size();
        if (m_type == Type::Object) return m_object.size();
        return 0;
    }

    // Array indexing (returns null for out-of-range) and object lookup.
    const Json& operator[](size_t index) const {
        if (m_type == Type::Array && index < m_array.size()) return m_array[index];
        static const Json null;
        return null;
    }
    Json& operator[](size_t index) {
        static Json null;
        if (m_type != Type::Array || index >= m_array.size()) m_array.resize(index + 1);
        return m_array[index];
    }

    // Parse a JSON document. Throws std::runtime_error on malformed input.
    static Json parse(const std::string& text);
    // Dump to a compact, deterministic string (object keys sorted).
    std::string dump() const;

private:
    Type m_type;
    bool m_bool = false;
    i64 m_int = 0;
    f64 m_float = 0.0;
    std::string m_string;
    std::vector<Json> m_array;
    std::map<std::string, Json> m_object; // std::map keeps keys sorted for determinism
};

} // namespace banal
