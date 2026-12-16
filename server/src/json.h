// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
// A small JSON value: enough for the server's settings file and the admin
// page's requests and replies.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

class Json {
public:
    enum Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(bool b) : t(Bool), b(b) {}
    Json(int n) : t(Number), n(n) {}
    Json(long n) : t(Number), n(double(n)) {}
    Json(double n) : t(Number), n(n) {}
    Json(const char* s) : t(String), s(s) {}
    Json(const std::string& s) : t(String), s(s) {}
    static Json array() { Json j; j.t = Array; return j; }
    static Json object() { Json j; j.t = Object; return j; }

    Type type() const { return t; }
    bool isNull() const { return t == Null; }
    bool isObject() const { return t == Object; }
    bool isArray() const { return t == Array; }

    bool boolean(bool def = false) const { return t == Bool ? b : t == Number ? n != 0 : def; }
    double number(double def = 0) const { return t == Number ? n : t == Bool ? (b ? 1 : 0) : def; }
    int integer(int def = 0) const { return t == Number ? int(n) : t == Bool ? (b ? 1 : 0) : def; }
    const std::string& str() const { return s; }
    std::string str(const std::string& def) const { return t == String ? s : def; }

    // Arrays
    size_t size() const { return t == Array ? a.size() : t == Object ? o.size() : 0; }
    const Json& operator[](size_t i) const { static Json none; return t == Array && i < a.size() ? a[i] : none; }
    Json& push(const Json& v) { if (t != Array) { *this = array(); } a.push_back(v); return a.back(); }
    std::vector<Json>& items() { return a; }
    const std::vector<Json>& items() const { return a; }

    // Objects
    const Json& operator[](const std::string& k) const {
        static Json none;
        if (t != Object) return none;
        auto it = o.find(k);
        return it == o.end() ? none : it->second;
    }
    const Json& operator[](const char* k) const { return (*this)[std::string(k)]; }
    Json& set(const std::string& k, const Json& v) { if (t != Object) *this = object(); return o[k] = v; }
    bool has(const std::string& k) const { return t == Object && o.count(k); }
    const std::map<std::string, Json>& fields() const { return o; }

    std::string dump(bool pretty = false) const { std::string out; write(out, pretty, 0); return out; }

    static Json parse(const std::string& text, bool* ok = nullptr) {
        size_t i = 0;
        bool good = true;
        Json v = parseValue(text, i, good);
        skip(text, i);
        if (i != text.size()) good = false;
        if (ok) *ok = good;
        return good ? v : Json();
    }

    static std::string quote(const std::string& s) {
        std::string out = "\"";
        for (unsigned char c : s) {
            switch (c) {
                case '"': out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); out += b; }
                    else out += char(c);
            }
        }
        return out + "\"";
    }

private:
    Type t = Null;
    bool b = false;
    double n = 0;
    std::string s;
    std::vector<Json> a;
    std::map<std::string, Json> o;

    void write(std::string& out, bool pretty, int depth) const {
        std::string pad = pretty ? "\n" + std::string(size_t(depth + 1) * 2, ' ') : "";
        std::string end = pretty ? "\n" + std::string(size_t(depth) * 2, ' ') : "";
        switch (t) {
            case Null: out += "null"; break;
            case Bool: out += b ? "true" : "false"; break;
            case Number: {
                char buf[32];
                if (n == double(long(n))) snprintf(buf, sizeof buf, "%ld", long(n));
                else snprintf(buf, sizeof buf, "%.10g", n);
                out += buf;
                break;
            }
            case String: out += quote(s); break;
            case Array:
                out += "[";
                for (size_t i = 0; i < a.size(); i++) { out += i ? "," : ""; out += pad; a[i].write(out, pretty, depth + 1); }
                out += a.empty() ? "]" : end + "]";
                break;
            case Object: {
                out += "{";
                bool first = true;
                for (auto& kv : o) {
                    out += first ? "" : ","; first = false;
                    out += pad + quote(kv.first) + (pretty ? ": " : ":");
                    kv.second.write(out, pretty, depth + 1);
                }
                out += o.empty() ? "}" : end + "}";
                break;
            }
        }
    }

    static void skip(const std::string& s, size_t& i) { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\r' || s[i] == '\t')) i++; }

    static Json parseValue(const std::string& s, size_t& i, bool& ok) {
        skip(s, i);
        if (i >= s.size()) { ok = false; return Json(); }
        char c = s[i];
        if (c == '{') {
            Json j = object(); i++;
            skip(s, i);
            if (i < s.size() && s[i] == '}') { i++; return j; }
            while (ok) {
                skip(s, i);
                if (i >= s.size() || s[i] != '"') { ok = false; break; }
                std::string k = parseString(s, i, ok);
                skip(s, i);
                if (i >= s.size() || s[i] != ':') { ok = false; break; }
                i++;
                j.o[k] = parseValue(s, i, ok);
                skip(s, i);
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == '}') { i++; break; }
                ok = false;
            }
            return j;
        }
        if (c == '[') {
            Json j = array(); i++;
            skip(s, i);
            if (i < s.size() && s[i] == ']') { i++; return j; }
            while (ok) {
                j.a.push_back(parseValue(s, i, ok));
                skip(s, i);
                if (i < s.size() && s[i] == ',') { i++; continue; }
                if (i < s.size() && s[i] == ']') { i++; break; }
                ok = false;
            }
            return j;
        }
        if (c == '"') return Json(parseString(s, i, ok));
        if (s.compare(i, 4, "true") == 0) { i += 4; return Json(true); }
        if (s.compare(i, 5, "false") == 0) { i += 5; return Json(false); }
        if (s.compare(i, 4, "null") == 0) { i += 4; return Json(); }
        const char* start = s.c_str() + i;
        char* e = nullptr;
        double v = strtod(start, &e);
        if (e == start) { ok = false; return Json(); }
        i += size_t(e - start);
        return Json(v);
    }

    static void utf8(std::string& out, unsigned cp) {
        if (cp < 0x80) out += char(cp);
        else if (cp < 0x800) { out += char(0xC0 | (cp >> 6)); out += char(0x80 | (cp & 0x3F)); }
        else { out += char(0xE0 | (cp >> 12)); out += char(0x80 | ((cp >> 6) & 0x3F)); out += char(0x80 | (cp & 0x3F)); }
    }

    static std::string parseString(const std::string& s, size_t& i, bool& ok) {
        std::string out;
        i++;                                    // the opening quote
        while (i < s.size() && s[i] != '"') {
            char c = s[i++];
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u':
                    if (i + 4 <= s.size()) { utf8(out, unsigned(strtoul(s.substr(i, 4).c_str(), nullptr, 16))); i += 4; }
                    break;
                default: out += e;
            }
        }
        if (i >= s.size()) { ok = false; return out; }
        i++;                                    // the closing quote
        return out;
    }
};
