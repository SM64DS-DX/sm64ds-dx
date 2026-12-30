#include "core/util/json.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace json {

namespace {

const Value kNull;

struct Parser {
    const char *p, *end;
    int depth = 0;
    void ws() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; }
    bool lit(const char *s) {
        const size_t n = std::strlen(s);
        if ((size_t)(end - p) < n || std::memcmp(p, s, n) != 0) return false;
        p += n;
        return true;
    }
    static void utf8(std::string &o, uint32_t c) {
        if (c < 0x80) o += (char)c;
        else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 0x3F)); }
        else if (c < 0x10000) { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | (c >> 6 & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
        else { o += (char)(0xF0 | c >> 18); o += (char)(0x80 | (c >> 12 & 0x3F)); o += (char)(0x80 | (c >> 6 & 0x3F)); o += (char)(0x80 | (c & 0x3F)); }
    }
    bool hex4(uint32_t &c) {
        if (end - p < 4) return false;
        c = 0;
        for (int i = 0; i < 4; ++i, ++p) {
            const char h = *p;
            c <<= 4;
            if (h >= '0' && h <= '9') c |= (uint32_t)(h - '0');
            else if (h >= 'a' && h <= 'f') c |= (uint32_t)(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') c |= (uint32_t)(h - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool string(std::string &o) {   // (p at the opening quote)
        ++p;
        for (;;) {
            const char *run = p;
            while (p < end && *p != '"' && *p != '\\' && (unsigned char)*p >= 0x20) ++p;
            o.append(run, (size_t)(p - run));
            if (p >= end || (unsigned char)*p < 0x20) return false;
            if (*p == '"') { ++p; return true; }
            if (++p >= end) return false;   // a backslash
            const char e = *p++;
            switch (e) {
            case '"': o += '"'; break;
            case '\\': o += '\\'; break;
            case '/': o += '/'; break;
            case 'b': o += '\b'; break;
            case 'f': o += '\f'; break;
            case 'n': o += '\n'; break;
            case 'r': o += '\r'; break;
            case 't': o += '\t'; break;
            case 'u': {
                uint32_t c;
                if (!hex4(c)) return false;
                if (c >= 0xD800 && c < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {   // a surrogate pair
                    const char *save = p;
                    p += 2;
                    uint32_t lo;
                    if (hex4(lo) && lo >= 0xDC00 && lo < 0xE000) c = 0x10000 + ((c - 0xD800) << 10) + (lo - 0xDC00);
                    else p = save;
                }
                utf8(o, c);
                break;
            }
            default: return false;
            }
        }
    }
    bool number(Value &v) {
        const char *s = p;
        if (p < end && *p == '-') ++p;
        if (p >= end || *p < '0' || *p > '9') return false;
        while (p < end && ((*p >= '0' && *p <= '9') || *p == '.' || *p == 'e' || *p == 'E' || *p == '+' || *p == '-')) ++p;
        const std::string t(s, (size_t)(p - s));
        char *e = nullptr;
        v.type = Value::number;
        v.num = std::strtod(t.c_str(), &e);
        return e && *e == 0;
    }
    bool value(Value &v) {
        ws();
        if (p >= end) return false;
        switch (*p) {
        case '{': {
            if (++depth > 512) return false;
            ++p;
            v.type = Value::object;
            ws();
            if (p < end && *p == '}') { ++p; --depth; return true; }
            for (;;) {
                ws();
                if (p >= end || *p != '"') return false;
                std::string k;
                if (!string(k)) return false;
                ws();
                if (p >= end || *p != ':') return false;
                ++p;
                v.obj.emplace_back(std::move(k), Value());
                if (!value(v.obj.back().second)) return false;
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; --depth; return true; }
                return false;
            }
        }
        case '[': {
            if (++depth > 512) return false;
            ++p;
            v.type = Value::array;
            ws();
            if (p < end && *p == ']') { ++p; --depth; return true; }
            for (;;) {
                v.arr.emplace_back();
                if (!value(v.arr.back())) return false;
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; --depth; return true; }
                return false;
            }
        }
        case '"': v.type = Value::string; return string(v.str);
        case 't': v.type = Value::boolean; v.b = true; return lit("true");
        case 'f': v.type = Value::boolean; v.b = false; return lit("false");
        case 'n': v.type = Value::null; return lit("null");
        default: return number(v);
        }
    }
};

}  // namespace

const Value &Value::operator[](const char *key) const {
    if (type != object) return kNull;
    for (size_t i = obj.size(); i-- > 0;)
        if (obj[i].first == key) return obj[i].second;
    return kNull;
}

const Value &Value::operator[](size_t i) const { return type == array && i < arr.size() ? arr[i] : kNull; }

double Value::as_double() const {
    if (type == number) return num;
    if (type == boolean) return b ? 1 : 0;
    if (type == string) return std::strtod(str.c_str(), nullptr);
    return 0;
}
int Value::as_int() const {
    if (type == string) return (int)std::strtol(str.c_str(), nullptr, 10);
    return (int)(long long)as_double();
}
uint32_t Value::as_uint() const {
    if (type == string) return (uint32_t)std::strtoll(str.c_str(), nullptr, 10);
    return (uint32_t)(long long)as_double();
}
float Value::as_float() const { return (float)as_double(); }

bool parse(const char *text, size_t n, Value &out) {
    out = Value();
    Parser ps{text, text + n};
    if (n >= 3 && (unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) ps.p += 3;   // a BOM
    if (!ps.value(out)) { out = Value(); return false; }
    ps.ws();
    if (ps.p != ps.end) { out = Value(); return false; }
    return true;
}

bool parse_file(const std::string &path, Value &out) {
    out = Value();
    FILE *f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::string t;
    char buf[1 << 16];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) t.append(buf, n);
    std::fclose(f);
    return parse(t.data(), t.size(), out);
}

}  // namespace json
