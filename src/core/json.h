// JSON (de)serialisation generated from C++26 static reflection.
// Any aggregate works; mark members that must not be saved with [[=json::skip]].
#pragma once
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstdint>
#include <format>
#include <meta>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace json {
struct Skip { bool operator==(const Skip&) const = default; };
inline constexpr Skip skip{};

template <class T> concept Seq = requires(T& v) { v.begin(); v.emplace_back(); };

consteval bool saved(std::meta::info m) { return std::meta::annotations_of_with_type(m, ^^Skip).empty(); }

template <class T> consteval auto members() {
    std::vector<std::meta::info> out;
    for (auto m : std::meta::nonstatic_data_members_of(^^T, std::meta::access_context::current()))
        if (saved(m)) out.push_back(m);
    return std::define_static_array(out);
}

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

template <class T> void write(std::string& o, const T& v, int depth = 0) {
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
        template for (constexpr auto m : members<T>()) {
            if (!first) o += ',';
            first = false;
            if (depth == 0) o += '\n';
            quote(o, std::meta::identifier_of(m));
            o += ':';
            write(o, v.[:m:], depth + 1);
        }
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
                bool hit = false;
                template for (constexpr auto m : members<T>()) {
                    if (!hit && key == std::meta::identifier_of(m)) { read(v.[:m:]); hit = true; }
                }
                if (!hit) ignore(0); // written by a newer version
            } while (peek(','));
            need('}');
        }
    }

private:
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
