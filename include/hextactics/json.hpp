// json.hpp — minimal dependency-free JSON parser/value for data-driven content.
//
// Supports the JSON subset the game needs: objects, arrays, strings, numbers,
// booleans and null. Good enough to drive units, maps and damage tables from
// external files (TЗ §4.1 — moddable data in external files, no core changes).
//
// This is intentionally small and header-only so the core engine carries no
// third-party dependency. It is not a spec-perfect parser (no \uXXXX surrogate
// pairs), but it is strict about structure and reports errors with positions.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <stdexcept>
#include <sstream>
#include <fstream>
#include <cmath>

namespace ht {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    JsonValue() : type_(Type::Null) {}
    JsonValue(bool b) : type_(Type::Bool), bool_(b) {}
    JsonValue(double n) : type_(Type::Number), num_(n) {}
    JsonValue(const std::string& s) : type_(Type::String), str_(s) {}

    Type type() const { return type_; }
    bool isNull()   const { return type_ == Type::Null; }
    bool isObject() const { return type_ == Type::Object; }
    bool isArray()  const { return type_ == Type::Array; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isBool()   const { return type_ == Type::Bool; }

    // Scalar accessors with sensible fallbacks so callers can stay terse.
    bool        asBool(bool d = false)   const { return type_ == Type::Bool ? bool_ : d; }
    double      asDouble(double d = 0.0) const { return type_ == Type::Number ? num_ : d; }
    int         asInt(int d = 0)         const { return type_ == Type::Number ? (int)std::llround(num_) : d; }
    std::string asString(const std::string& d = "") const { return type_ == Type::String ? str_ : d; }

    const std::vector<JsonValue>& items() const { return arr_; }
    const std::map<std::string, JsonValue>& fields() const { return obj_; }

    // Object lookup; returns a static Null value when absent.
    const JsonValue& operator[](const std::string& key) const {
        static const JsonValue null;
        auto it = obj_.find(key);
        return it == obj_.end() ? null : it->second;
    }
    bool has(const std::string& key) const { return obj_.count(key) > 0; }

    // Array access.
    const JsonValue& operator[](size_t i) const {
        static const JsonValue null;
        return i < arr_.size() ? arr_[i] : null;
    }
    size_t size() const { return type_ == Type::Array ? arr_.size() : obj_.size(); }

    static JsonValue makeArray()  { JsonValue v; v.type_ = Type::Array;  return v; }
    static JsonValue makeObject() { JsonValue v; v.type_ = Type::Object; return v; }
    void push(JsonValue v) { arr_.push_back(std::move(v)); }
    void set(const std::string& k, JsonValue v) { obj_[k] = std::move(v); }

    // Parse from a string. Throws std::runtime_error on malformed input.
    static JsonValue parse(const std::string& text) {
        Parser p(text);
        p.skipWs();
        JsonValue v = p.parseValue();
        p.skipWs();
        if (!p.atEnd())
            p.fail("trailing characters after JSON value");
        return v;
    }

    // Parse from a file path. Throws if the file cannot be opened.
    static JsonValue parseFile(const std::string& path) {
        std::ifstream f(path, std::ios::binary);
        if (!f) throw std::runtime_error("cannot open JSON file: " + path);
        std::stringstream ss;
        ss << f.rdbuf();
        return parse(ss.str());
    }

private:
    Type type_;
    bool bool_ = false;
    double num_ = 0.0;
    std::string str_;
    std::vector<JsonValue> arr_;
    std::map<std::string, JsonValue> obj_;

    struct Parser {
        const std::string& s;
        size_t i = 0;
        explicit Parser(const std::string& src) : s(src) {}

        bool atEnd() const { return i >= s.size(); }
        char peek() const { return s[i]; }

        [[noreturn]] void fail(const std::string& msg) const {
            std::ostringstream os;
            os << "JSON parse error at offset " << i << ": " << msg;
            throw std::runtime_error(os.str());
        }

        void skipWs() {
            while (i < s.size()) {
                char c = s[i];
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { ++i; continue; }
                if (c == '/') { // tolerate // and /* */ comments for hand-edited data
                    if (i + 1 < s.size() && s[i + 1] == '/') {
                        i += 2; while (i < s.size() && s[i] != '\n') ++i; continue;
                    }
                    if (i + 1 < s.size() && s[i + 1] == '*') {
                        i += 2;
                        while (i + 1 < s.size() && !(s[i] == '*' && s[i + 1] == '/')) ++i;
                        i += 2; continue;
                    }
                }
                break;
            }
        }

        JsonValue parseValue() {
            skipWs();
            if (atEnd()) fail("unexpected end of input");
            char c = peek();
            switch (c) {
                case '{': return parseObject();
                case '[': return parseArray();
                case '"': return JsonValue(parseString());
                case 't': case 'f': return parseBool();
                case 'n': return parseNull();
                default:
                    if (c == '-' || (c >= '0' && c <= '9')) return parseNumber();
                    fail("unexpected character");
            }
        }

        JsonValue parseObject() {
            JsonValue v = makeObject();
            ++i; // consume {
            skipWs();
            if (!atEnd() && peek() == '}') { ++i; return v; }
            while (true) {
                skipWs();
                if (atEnd() || peek() != '"') fail("expected object key string");
                std::string key = parseString();
                skipWs();
                if (atEnd() || peek() != ':') fail("expected ':' after key");
                ++i;
                v.obj_[key] = parseValue();
                skipWs();
                if (atEnd()) fail("unterminated object");
                char c = peek();
                if (c == ',') { ++i; continue; }
                if (c == '}') { ++i; break; }
                fail("expected ',' or '}' in object");
            }
            return v;
        }

        JsonValue parseArray() {
            JsonValue v = makeArray();
            ++i; // consume [
            skipWs();
            if (!atEnd() && peek() == ']') { ++i; return v; }
            while (true) {
                v.arr_.push_back(parseValue());
                skipWs();
                if (atEnd()) fail("unterminated array");
                char c = peek();
                if (c == ',') { ++i; continue; }
                if (c == ']') { ++i; break; }
                fail("expected ',' or ']' in array");
            }
            return v;
        }

        std::string parseString() {
            ++i; // consume opening quote
            std::string out;
            while (!atEnd()) {
                char c = s[i++];
                if (c == '"') return out;
                if (c == '\\') {
                    if (atEnd()) fail("unterminated escape");
                    char e = s[i++];
                    switch (e) {
                        case '"':  out += '"';  break;
                        case '\\': out += '\\'; break;
                        case '/':  out += '/';  break;
                        case 'b':  out += '\b'; break;
                        case 'f':  out += '\f'; break;
                        case 'n':  out += '\n'; break;
                        case 'r':  out += '\r'; break;
                        case 't':  out += '\t'; break;
                        case 'u': {
                            if (i + 4 > s.size()) fail("bad \\u escape");
                            unsigned code = 0;
                            for (int k = 0; k < 4; ++k) {
                                char h = s[i++];
                                code <<= 4;
                                if (h >= '0' && h <= '9') code |= (h - '0');
                                else if (h >= 'a' && h <= 'f') code |= (h - 'a' + 10);
                                else if (h >= 'A' && h <= 'F') code |= (h - 'A' + 10);
                                else fail("bad hex digit in \\u escape");
                            }
                            // Encode the BMP code point as UTF-8 (surrogate pairs
                            // are passed through as-is — adequate for game data).
                            if (code < 0x80) {
                                out += (char)code;
                            } else if (code < 0x800) {
                                out += (char)(0xC0 | (code >> 6));
                                out += (char)(0x80 | (code & 0x3F));
                            } else {
                                out += (char)(0xE0 | (code >> 12));
                                out += (char)(0x80 | ((code >> 6) & 0x3F));
                                out += (char)(0x80 | (code & 0x3F));
                            }
                            break;
                        }
                        default: fail("invalid escape character");
                    }
                } else {
                    out += c;
                }
            }
            fail("unterminated string");
        }

        JsonValue parseNumber() {
            size_t start = i;
            if (peek() == '-') ++i;
            while (!atEnd() && std::isdigit((unsigned char)peek())) ++i;
            if (!atEnd() && peek() == '.') { ++i; while (!atEnd() && std::isdigit((unsigned char)peek())) ++i; }
            if (!atEnd() && (peek() == 'e' || peek() == 'E')) {
                ++i;
                if (!atEnd() && (peek() == '+' || peek() == '-')) ++i;
                while (!atEnd() && std::isdigit((unsigned char)peek())) ++i;
            }
            return JsonValue(std::stod(s.substr(start, i - start)));
        }

        JsonValue parseBool() {
            if (s.compare(i, 4, "true") == 0) { i += 4; return JsonValue(true); }
            if (s.compare(i, 5, "false") == 0) { i += 5; return JsonValue(false); }
            fail("invalid literal");
        }

        JsonValue parseNull() {
            if (s.compare(i, 4, "null") == 0) { i += 4; return JsonValue(); }
            fail("invalid literal");
        }
    };
};

} // namespace ht
