// JSON (de)serialisation through explicit, compile-time field tables.
// Specialise Fields<T> for each saved type; omitted members are not persisted.
#pragma once
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <format>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <vector>

namespace json {
template <class T, class M> struct Field {
    std::string_view name;
    M T::*member;
};

template <class T, class M> constexpr Field<T, M> field(std::string_view name, M T::*member) {
    return {name, member};
}

template <class T> struct Fields;
template <class T> constexpr auto fields() { return Fields<T>::get(); }

template <class T> concept Seq = requires(T& v) { v.begin(); v.emplace_back(); };

inline void quote(std::string& o, std::string_view s) {
    o += '"';
    for (char c : s) {
        if (c == '"' || c == '\\') { o += '\\'; o += c; }
        else if (c == '\n') o += "\\n";
        else if (static_cast<unsigned char>(c) < 0x20) o += std::format("\\u{:04x}", int(c));
        else o += c;
    }
    o += '"';
}

template <class T> void write(std::string& o, const T& v, int depth = 0);

template <class T, class M>
void writeField(std::string& o, const T& v, Field<T, M> f, bool& first, int depth) {
    if (!first) o += ',';
    first = false;
    if (depth == 0) o += '\n';
    quote(o, f.name);
    o += ':';
    write(o, v.*(f.member), depth + 1);
}

template <class T> void write(std::string& o, const T& v, int depth) {
    if constexpr (std::same_as<T, bool>) o += v ? "true" : "false";
    else if constexpr (std::is_arithmetic_v<T>) std::format_to(std::back_inserter(o), "{}", v);
    else if constexpr (std::same_as<T, std::string>) quote(o, v);
    else if constexpr (Seq<T>) {
        o += '[';
        bool first = true;
        for (auto& e : v) {
            if (!first) o += ',';
            first = false;
            if (depth < 3) { o += '\n'; o.append(size_t(depth + 1), ' '); }
            write(o, e, depth + 1);
        }
        o += ']';
    } else {
        o += '{';
        bool first = true;
        std::apply([&](auto... f) { (writeField(o, v, f, first, depth), ...); }, fields<T>());
        o += '}';
    }
}

class Reader {
public:
    explicit Reader(std::string_view s) : s(s) {}

    template <class T> void read(T& v) {
        ws();
        if constexpr (std::same_as<T, bool>) {
            if (eat("true")) v = true;
            else if (eat("false")) v = false;
            else fail("bool");
        } else if constexpr (std::is_arithmetic_v<T>) {
            double d = 0;
            auto [p, ec] = std::from_chars(s.data() + i, s.data() + s.size(), d);
            if (ec != std::errc{} || !std::isfinite(d)) fail("number");
            i = size_t(p - s.data());
            if constexpr (std::is_integral_v<T>)
                if (d < double(std::numeric_limits<T>::min()) || d > double(std::numeric_limits<T>::max())) fail("integer in range");
            v = T(d);
        } else if constexpr (std::same_as<T, std::string>) v = str();
        else if constexpr (Seq<T>) {
            v.clear();
            need('[');
            if (peek(']')) return;
            do read(v.emplace_back()); while (peek(','));
            need(']');
        } else {
            need('{');
            if (peek('}')) return;
            do {
                ws();
                std::string key = str();
                need(':');
                bool hit = std::apply([&](auto... f) {
                    return (readField(v, key, f) || ...);
                }, fields<T>());
                if (!hit) ignore(0); // written by a newer version
            } while (peek(','));
            need('}');
        }
    }

private:
    template <class T, class M> bool readField(T& v, std::string_view key, Field<T, M> f) {
        if (key != f.name) return false;
        read(v.*(f.member));
        return true;
    }
    [[noreturn]] void fail(const char* what) { throw std::runtime_error(std::format("expected {} at byte {}", what, i)); }
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) ++i; }
    bool eat(std::string_view t) { if (!s.substr(i).starts_with(t)) return false; i += t.size(); return true; }
    bool peek(char c) { ws(); if (i < s.size() && s[i] == c) { ++i; return true; } return false; }
    void need(char c) { if (!peek(c)) { char b[2] = {c, 0}; fail(b); } }
    std::string str() {
        need('"');
        std::string o;
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') { o += c; continue; }
            if (i >= s.size()) break;
            c = s[i++];
            if (c == 'n') o += '\n';
            else if (c == 't') o += '\t';
            else if (c == 'u') {
                unsigned u = 0;
                if (i + 4 > s.size()) fail("escape");
                std::from_chars(s.data() + i, s.data() + i + 4, u, 16);
                i += 4;
                o += u < 0x80 ? char(u) : '?';
            } else o += c;
        }
        if (i >= s.size()) fail("closing quote");
        ++i;
        return o;
    }
    void ignore(int depth) {
        if (depth > 64) fail("less nesting");
        ws();
        if (i >= s.size()) fail("value");
        if (s[i] == '"') { str(); return; }
        if (s[i] == '{' || s[i] == '[') {
            char close = s[i] == '{' ? '}' : ']';
            ++i;
            if (peek(close)) return;
            do {
                if (close == '}') { ws(); str(); need(':'); }
                ignore(depth + 1);
            } while (peek(','));
            need(close);
            return;
        }
        size_t b = i;
        while (i < s.size() && !std::string_view(",]} \n\r\t").contains(s[i])) ++i;
        if (b == i) fail("value");
    }
    std::string_view s;
    size_t i = 0;
};
} // namespace json
