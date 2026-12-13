// A small JSON reader and writer: enough for the network library's events and the match information we publish.
#pragma once
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <new>

struct JVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj } type = Null;
    double num = 0; bool b = false;
    char* str = nullptr;                 // Str: the text; Obj members: their key (in kids[i].key)
    char* key = nullptr;
    JVal* kids = nullptr; int n = 0;
    void Free() { free(str); free(key); for (int i = 0; i < n; i++) kids[i].Free(); free(kids); str = key = nullptr; kids = nullptr; n = 0; type = Null; }
    const JVal* Get(const char* k) const { if (type != Obj) return nullptr; for (int i = 0; i < n; i++) if (kids[i].key && !strcmp(kids[i].key, k)) return &kids[i]; return nullptr; }
    const char* S(const char* k, const char* d = "") const { const JVal* v = Get(k); return v && v->type == Str ? v->str : d; }
    double N(const char* k, double d = 0) const { const JVal* v = Get(k); return v && v->type == Num ? v->num : d; }
    bool B(const char* k, bool d = false) const { const JVal* v = Get(k); return v && v->type == Bool ? v->b : d; }
};

struct JParse {
    const char* p;
    void Ws() { while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++; }
    static void Put(char*& o, size_t& len, size_t& cap, unsigned c) {
        char tmp[4]; int k = 0;
        if (c < 0x80) tmp[k++] = (char)c; else if (c < 0x800) { tmp[k++] = (char)(0xc0 | c >> 6); tmp[k++] = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { tmp[k++] = (char)(0xe0 | c >> 12); tmp[k++] = (char)(0x80 | ((c >> 6) & 63)); tmp[k++] = (char)(0x80 | (c & 63)); }
        else { tmp[k++] = (char)(0xf0 | c >> 18); tmp[k++] = (char)(0x80 | ((c >> 12) & 63)); tmp[k++] = (char)(0x80 | ((c >> 6) & 63)); tmp[k++] = (char)(0x80 | (c & 63)); }
        if (len + k + 1 > cap) { cap = (cap + k + 1) * 2; o = (char*)realloc(o, cap); }
        memcpy(o + len, tmp, k); len += k; o[len] = 0;
    }
    static unsigned Hex4(const char* s) { unsigned v = 0; for (int i = 0; i < 4; i++) { char c = s[i]; v = v * 16 + (c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0); } return v; }
    char* String() {                      // at the opening quote
        if (*p != '"') return nullptr; p++;
        size_t len = 0, cap = 16; char* o = (char*)malloc(cap); o[0] = 0;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) { p++; char c = *p++;
                if (c == 'n') Put(o, len, cap, '\n'); else if (c == 't') Put(o, len, cap, '\t'); else if (c == 'r') Put(o, len, cap, '\r');
                else if (c == 'b') Put(o, len, cap, '\b'); else if (c == 'f') Put(o, len, cap, '\f');
                else if (c == 'u' && strlen(p) >= 4) { unsigned u = Hex4(p); p += 4;
                    if (u >= 0xd800 && u < 0xdc00 && p[0] == '\\' && p[1] == 'u') { unsigned l = Hex4(p + 2); if (l >= 0xdc00 && l < 0xe000) { u = 0x10000 + ((u - 0xd800) << 10) + (l - 0xdc00); p += 6; } }
                    Put(o, len, cap, u); }
                else Put(o, len, cap, (unsigned char)c); }
            else Put(o, len, cap, (unsigned char)*p++);
        }
        if (*p == '"') p++;
        return o;
    }
    bool Value(JVal& v, int depth = 0) {
        Ws(); if (depth > 32) return false;
        if (*p == '{') { p++; v.type = JVal::Obj; int cap = 0;
            for (;;) { Ws(); if (*p == '}') { p++; return true; }
                if (*p != '"') return false; char* k = String(); Ws(); if (*p != ':') { free(k); return false; } p++;
                if (v.n == cap) { cap = cap ? cap * 2 : 4; v.kids = (JVal*)realloc(v.kids, cap * sizeof(JVal)); }
                JVal* c = new (&v.kids[v.n]) JVal(); v.n++; c->key = k; if (!Value(*c, depth + 1)) return false;
                Ws(); if (*p == ',') { p++; continue; } if (*p == '}') { p++; return true; } return false; } }
        if (*p == '[') { p++; v.type = JVal::Arr; int cap = 0;
            for (;;) { Ws(); if (*p == ']') { p++; return true; }
                if (v.n == cap) { cap = cap ? cap * 2 : 4; v.kids = (JVal*)realloc(v.kids, cap * sizeof(JVal)); }
                JVal* c = new (&v.kids[v.n]) JVal(); v.n++; if (!Value(*c, depth + 1)) return false;
                Ws(); if (*p == ',') { p++; continue; } if (*p == ']') { p++; return true; } return false; } }
        if (*p == '"') { v.type = JVal::Str; v.str = String(); return v.str != nullptr; }
        if (!strncmp(p, "true", 4)) { p += 4; v.type = JVal::Bool; v.b = true; return true; }
        if (!strncmp(p, "false", 5)) { p += 5; v.type = JVal::Bool; v.b = false; return true; }
        if (!strncmp(p, "null", 4)) { p += 4; v.type = JVal::Null; return true; }
        char* e = nullptr; double d = strtod(p, &e); if (e == p) return false; p = e; v.type = JVal::Num; v.num = d; return true;
    }
};
inline bool JsonParse(const char* text, JVal& out) { out.Free(); JParse j{ text }; return j.Value(out); }

// Writing: a growing buffer.
struct JOut {
    char* b = nullptr; size_t n = 0, cap = 0;
    ~JOut() { free(b); }
    void Raw(const char* s, size_t k) { if (n + k + 1 > cap) { cap = (n + k + 1) * 2 + 64; b = (char*)realloc(b, cap); } memcpy(b + n, s, k); n += k; b[n] = 0; }
    void Raw(const char* s) { Raw(s, strlen(s)); }
    void Str(const char* s) {
        Raw("\"", 1);
        for (const unsigned char* q = (const unsigned char*)(s ? s : ""); *q; q++) {
            if (*q == '"' || *q == '\\') { char t[2] = { '\\', (char)*q }; Raw(t, 2); }
            else if (*q < 0x20) { char t[8]; snprintf(t, sizeof t, "\\u%04x", *q); Raw(t); }
            else Raw((const char*)q, 1);
        }
        Raw("\"", 1);
    }
    void Num(double v) { char t[40]; if (v == (long long)v && v < 9e15 && v > -9e15) snprintf(t, sizeof t, "%lld", (long long)v); else snprintf(t, sizeof t, "%.17g", v); Raw(t); }
    const char* Text() { if (!b) Raw("", 0); return b; }
};
