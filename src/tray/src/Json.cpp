#include "undulate/tray/Json.hpp"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace undulate::tray::json {

namespace {

class Parser {
public:
    explicit Parser(std::string_view src) : src_(src) {}

    bool parseValue(Value& out, std::string& err) {
        skipWhitespace();
        if (pos_ >= src_.size()) {
            err = "Unexpected end of JSON";
            return false;
        }
        const char ch = src_[pos_];
        if (ch == '{') return parseObject(out, err);
        if (ch == '[') return parseArray(out, err);
        if (ch == '"') {
            std::string s;
            if (!parseString(s, err)) return false;
            out = Value(std::move(s));
            return true;
        }
        if (ch == 't') return matchLiteral("true", Value(true), out, err);
        if (ch == 'f') return matchLiteral("false", Value(false), out, err);
        if (ch == 'n') return matchLiteral("null", Value(nullptr), out, err);
        if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
            return parseNumber(out, err);
        }
        err = std::string("Unexpected token at index ") + std::to_string(pos_);
        return false;
    }

    void skipWhitespace() {
        while (pos_ < src_.size() && std::isspace(static_cast<unsigned char>(src_[pos_]))) {
            ++pos_;
        }
    }

    size_t pos() const noexcept { return pos_; }
    size_t size() const noexcept { return src_.size(); }

private:
    bool matchLiteral(std::string_view lit, const Value& val, Value& out, std::string& err) {
        if (src_.substr(pos_, lit.size()) == lit) {
            pos_ += lit.size();
            out = val;
            return true;
        }
        err = "Invalid literal";
        return false;
    }

    bool parseString(std::string& out, std::string& err) {
        if (src_[pos_] != '"') {
            err = "Expected '\"'";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < src_.size()) {
            const char c = src_[pos_++];
            if (c == '"') {
                return true;
            }
            if (c == '\\') {
                if (pos_ >= src_.size()) {
                    err = "Unterminated escape";
                    return false;
                }
                const char esc = src_[pos_++];
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    if (pos_ + 4 > src_.size()) {
                        err = "Invalid \\u escape";
                        return false;
                    }
                    unsigned int cp = 0;
                    for (int i = 0; i < 4; ++i) {
                        const char h = src_[pos_++];
                        cp <<= 4;
                        if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
                        else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
                        else {
                            err = "Invalid hex in \\u";
                            return false;
                        }
                    }
                    if (cp < 0x80) {
                        out.push_back(static_cast<char>(cp));
                    } else if (cp < 0x800) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default:
                    err = "Unknown escape sequence";
                    return false;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool parseNumber(Value& out, std::string& err) {
        const size_t start = pos_;
        if (src_[pos_] == '-') ++pos_;
        while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        if (pos_ < src_.size() && src_[pos_] == '.') {
            ++pos_;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        if (pos_ < src_.size() && (src_[pos_] == 'e' || src_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < src_.size() && (src_[pos_] == '+' || src_[pos_] == '-')) ++pos_;
            while (pos_ < src_.size() && std::isdigit(static_cast<unsigned char>(src_[pos_]))) ++pos_;
        }
        const std::string numStr(src_.substr(start, pos_ - start));
        char* endPtr = nullptr;
        const double val = std::strtod(numStr.c_str(), &endPtr);
        if (endPtr != numStr.c_str() + numStr.size() || !std::isfinite(val)) {
            err = "Invalid number";
            return false;
        }
        out = Value(val);
        return true;
    }

    bool parseArray(Value& out, std::string& err) {
        ++pos_; // '['
        Array arr;
        skipWhitespace();
        if (pos_ < src_.size() && src_[pos_] == ']') {
            ++pos_;
            out = Value(std::move(arr));
            return true;
        }
        while (pos_ < src_.size()) {
            Value elem;
            if (!parseValue(elem, err)) return false;
            arr.push_back(std::move(elem));
            skipWhitespace();
            if (pos_ >= src_.size()) break;
            if (src_[pos_] == ']') {
                ++pos_;
                out = Value(std::move(arr));
                return true;
            }
            if (src_[pos_] != ',') {
                err = "Expected ',' or ']' in array";
                return false;
            }
            ++pos_;
        }
        err = "Unterminated array";
        return false;
    }

    bool parseObject(Value& out, std::string& err) {
        ++pos_; // '{'
        Object obj;
        skipWhitespace();
        if (pos_ < src_.size() && src_[pos_] == '}') {
            ++pos_;
            out = Value(std::move(obj));
            return true;
        }
        while (pos_ < src_.size()) {
            skipWhitespace();
            if (pos_ >= src_.size() || src_[pos_] != '"') {
                err = "Expected object key string";
                return false;
            }
            std::string key;
            if (!parseString(key, err)) return false;
            skipWhitespace();
            if (pos_ >= src_.size() || src_[pos_] != ':') {
                err = "Expected ':' after object key";
                return false;
            }
            ++pos_;
            Value val;
            if (!parseValue(val, err)) return false;
            obj[std::move(key)] = std::move(val);
            skipWhitespace();
            if (pos_ >= src_.size()) break;
            if (src_[pos_] == '}') {
                ++pos_;
                out = Value(std::move(obj));
                return true;
            }
            if (src_[pos_] != ',') {
                err = "Expected ',' or '}' in object";
                return false;
            }
            ++pos_;
        }
        err = "Unterminated object";
        return false;
    }

    std::string_view src_;
    size_t pos_ = 0;
};

void escapeJsonString(std::ostringstream& oss, const std::string& s) {
    oss << '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': oss << "\\\""; break;
        case '\\': oss << "\\\\"; break;
        case '\b': oss << "\\b"; break;
        case '\f': oss << "\\f"; break;
        case '\n': oss << "\\n"; break;
        case '\r': oss << "\\r"; break;
        case '\t': oss << "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8]{};
                std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                oss << buf;
            } else {
                oss << static_cast<char>(c);
            }
            break;
        }
    }
    oss << '"';
}

void dumpValue(std::ostringstream& oss, const Value& v, bool pretty, int indent) {
    if (v.isNull()) {
        oss << "null";
    } else if (v.isBool()) {
        oss << (v.asBool() ? "true" : "false");
    } else if (v.isNumber()) {
        const double d = v.asNumber();
        if (!std::isfinite(d)) {
            oss << "0";
        } else if (std::floor(d) == d && std::abs(d) < 1e15) {
            oss << static_cast<long long>(d);
        } else {
            char buf[48]{};
            std::snprintf(buf, sizeof(buf), "%.6g", d);
            oss << buf;
        }
    } else if (v.isString()) {
        escapeJsonString(oss, v.asString());
    } else if (v.isArray()) {
        const auto& arr = v.asArray();
        oss << '[';
        for (size_t i = 0; i < arr.size(); ++i) {
            if (i > 0) oss << ',';
            if (pretty) {
                oss << '\n' << std::string((indent + 1) * 2, ' ');
            }
            dumpValue(oss, arr[i], pretty, indent + 1);
        }
        if (pretty && !arr.empty()) {
            oss << '\n' << std::string(indent * 2, ' ');
        }
        oss << ']';
    } else if (v.isObject()) {
        const auto& obj = v.asObject();
        oss << '{';
        size_t idx = 0;
        for (const auto& [k, val] : obj) {
            if (idx++ > 0) oss << ',';
            if (pretty) {
                oss << '\n' << std::string((indent + 1) * 2, ' ');
            }
            escapeJsonString(oss, k);
            oss << (pretty ? ": " : ":");
            dumpValue(oss, val, pretty, indent + 1);
        }
        if (pretty && !obj.empty()) {
            oss << '\n' << std::string(indent * 2, ' ');
        }
        oss << '}';
    }
}

} // namespace

std::string Value::dump(bool pretty) const {
    std::ostringstream oss;
    dumpValue(oss, *this, pretty, 0);
    return oss.str();
}

bool parse(std::string_view text, Value& out, std::string* errorOut) {
    Parser p(text);
    std::string err;
    if (!p.parseValue(out, err)) {
        if (errorOut) *errorOut = err;
        return false;
    }
    p.skipWhitespace();
    if (p.pos() != p.size()) {
        if (errorOut) *errorOut = "Trailing characters after JSON value";
        return false;
    }
    return true;
}

} // namespace undulate::tray::json
