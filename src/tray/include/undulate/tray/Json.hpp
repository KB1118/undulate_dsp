#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace undulate::tray::json {

struct Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

struct Value {
    using Variant = std::variant<std::nullptr_t, bool, double, std::string, Array, Object>;
    Variant data;

    Value() : data(nullptr) {}
    Value(std::nullptr_t) : data(nullptr) {}
    Value(bool b) : data(b) {}
    Value(int i) : data(static_cast<double>(i)) {}
    Value(uint32_t u) : data(static_cast<double>(u)) {}
    Value(uint64_t u) : data(static_cast<double>(u)) {}
    Value(double d) : data(d) {}
    Value(const char* s) : data(std::string(s ? s : "")) {}
    Value(std::string s) : data(std::move(s)) {}
    Value(Array a) : data(std::move(a)) {}
    Value(Object o) : data(std::move(o)) {}

    bool isNull() const noexcept { return std::holds_alternative<std::nullptr_t>(data); }
    bool isBool() const noexcept { return std::holds_alternative<bool>(data); }
    bool isNumber() const noexcept { return std::holds_alternative<double>(data); }
    bool isString() const noexcept { return std::holds_alternative<std::string>(data); }
    bool isArray() const noexcept { return std::holds_alternative<Array>(data); }
    bool isObject() const noexcept { return std::holds_alternative<Object>(data); }

    bool asBool(bool fallback = false) const noexcept {
        return isBool() ? std::get<bool>(data) : fallback;
    }
    double asNumber(double fallback = 0.0) const noexcept {
        return isNumber() ? std::get<double>(data) : fallback;
    }
    int asInt(int fallback = 0) const noexcept {
        return isNumber() ? static_cast<int>(std::get<double>(data)) : fallback;
    }
    std::string asString(std::string fallback = {}) const {
        return isString() ? std::get<std::string>(data) : std::move(fallback);
    }
    const Array& asArray() const {
        static const Array empty;
        return isArray() ? std::get<Array>(data) : empty;
    }
    const Object& asObject() const {
        static const Object empty;
        return isObject() ? std::get<Object>(data) : empty;
    }

    const Value* get(std::string_view key) const {
        if (!isObject()) return nullptr;
        const auto& obj = std::get<Object>(data);
        auto it = obj.find(std::string(key));
        return it == obj.end() ? nullptr : &it->second;
    }

    bool getBool(std::string_view key, bool fallback = false) const {
        const auto* v = get(key);
        return v ? v->asBool(fallback) : fallback;
    }
    double getNumber(std::string_view key, double fallback = 0.0) const {
        const auto* v = get(key);
        return v ? v->asNumber(fallback) : fallback;
    }
    std::string getString(std::string_view key, std::string fallback = {}) const {
        const auto* v = get(key);
        return v ? v->asString(std::move(fallback)) : std::move(fallback);
    }

    std::string dump(bool pretty = false) const;
};

bool parse(std::string_view text, Value& out, std::string* errorOut = nullptr);

} // namespace undulate::tray::json
