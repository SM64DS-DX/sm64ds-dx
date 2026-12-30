// JSON, read: the packs' manifests and indexes (in place of Foundation's NSJSONSerialization). A value read from a
// file is a tree of Values; asking for what is not there (a missing key, an index past the end, a key of something that
// is not an object) gives a null Value, so a lookup chain needs no checks on the way. The number accessors read as
// Foundation's did: a number truncated toward zero for an int, a string's leading number, anything else 0.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace json {

struct Value {
    enum Type { null, boolean, number, string, array, object };
    Type type = null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<Value> arr;
    std::vector<std::pair<std::string, Value>> obj;   // in the file's order (a key twice: the last one counts)

    bool is_null() const { return type == null; }
    bool is_string() const { return type == string; }
    bool is_array() const { return type == array; }
    bool is_object() const { return type == object; }
    const Value &operator[](const char *key) const;   // an object's member (null if none)
    const Value &operator[](size_t i) const;          // an array's element (null if none)
    size_t size() const { return type == array ? arr.size() : type == object ? obj.size() : 0; }
    int as_int() const;
    uint32_t as_uint() const;
    float as_float() const;
    double as_double() const;
};

bool parse(const char *text, size_t n, Value &out);   // false: not JSON (out is null)
bool parse_file(const std::string &path, Value &out); // false: no file, or not JSON

}  // namespace json
