#pragma once
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>
// Un petit lecteur JSON : ce qui manque se lit comme vide, jamais d'erreur.
struct J {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    double n = 0;
    std::string s;
    std::vector<J> a;
    std::vector<std::pair<std::string, J>> o;
    static const J& none() { static const J j; return j; }
    const J& operator[](const char* k) const { for (auto& p : o) if (p.first == k) return p.second; return none(); }
    const J& operator[](int i) const { return i >= 0 && i < (int)a.size() ? a[i] : none(); }
    explicit operator bool() const { return t != Null; }
    std::string str() const { return t == Str ? s : std::string(); }
    static J parse(const std::string& x) { const char* p = x.c_str(); return val(p, p + x.size(), 0); }
private:
    static void ws(const char*& p, const char* e) { while (p < e && (unsigned char)*p <= ' ') p++; }
    static void put(std::string& s, unsigned c) {
        if (c < 0x80) s += (char)c;
        else if (c < 0x800) s += (char)(0xC0 | c >> 6), s += (char)(0x80 | (c & 63));
        else if (c < 0x10000) s += (char)(0xE0 | c >> 12), s += (char)(0x80 | (c >> 6 & 63)), s += (char)(0x80 | (c & 63));
        else s += (char)(0xF0 | c >> 18), s += (char)(0x80 | (c >> 12 & 63)), s += (char)(0x80 | (c >> 6 & 63)), s += (char)(0x80 | (c & 63));
    }
    static unsigned hex(const char*& p, const char* e) { unsigned v = 0; for (int i = 0; i < 4 && p < e; i++, p++) { char c = *p; v = v * 16 + (c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0'); } return v; }
    static std::string text(const char*& p, const char* e) {
        std::string s;
        for (p++; p < e && *p != '"';) {
            if (*p != '\\') { s += *p++; continue; }
            if (++p >= e) break;
            char c = *p++;
            if (c == 'u') {
                unsigned v = hex(p, e);
                if (v >= 0xD800 && v < 0xDC00 && e - p > 6 && p[0] == '\\' && p[1] == 'u') p += 2, v = 0x10000 + ((v - 0xD800) << 10) + ((hex(p, e) - 0xDC00) & 0x3FF);
                put(s, v);
            } else s += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c == 'b' || c == 'f' ? ' ' : c;
        }
        if (p < e) p++;
        return s;
    }
    static J val(const char*& p, const char* e, int d) {
        J j;
        ws(p, e);
        if (p >= e || d > 200) { p = e; return j; }
        if (*p == '"') return j.t = Str, j.s = text(p, e), j;
        if (*p == '{' || *p == '[') {
            const bool ob = *p++ == '{';
            j.t = ob ? Obj : Arr;
            for (;;) {
                ws(p, e);
                if (p >= e) return j;
                if (*p == '}' || *p == ']') return p++, j;
                if (*p == ',') { p++; continue; }
                if (ob) {
                    if (*p != '"') { p = e; return j; }
                    std::string k = text(p, e);
                    ws(p, e);
                    if (p < e && *p == ':') p++;
                    j.o.emplace_back(std::move(k), val(p, e, d + 1));
                } else j.a.push_back(val(p, e, d + 1));
            }
        }
        const char* b = p;
        while (p < e && *p != ',' && *p != '}' && *p != ']' && (unsigned char)*p > ' ') p++;
        if (p == b) { p = e; return j; }
        if (*b == 't' || *b == 'f') j.t = Bool, j.n = *b == 't';
        else if (*b != 'n') j.t = Num, j.n = atof(std::string(b, p).c_str());
        return j;
    }
};
