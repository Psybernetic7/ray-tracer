#ifndef JSON_H
#define JSON_H

#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>


// A small JSON reader: enough for Overpass API responses, without pulling a big library into
// the WebAssembly module. It builds a tree of values; objects keep their keys in order and are
// searched linearly, which suits OSM's small tag lists. Numbers are doubles, as in JavaScript.
//
// Strict where it is cheap (unterminated strings, bad escapes and trailing garbage are errors),
// and it never throws: parse() reports failure and where it happened.
class json_value {
  public:
    enum class kind { null, boolean, number, string, array, object };

    kind type() const { return k; }
    bool is_null() const   { return k == kind::null; }
    bool is_number() const { return k == kind::number; }
    bool is_string() const { return k == kind::string; }
    bool is_array() const  { return k == kind::array; }
    bool is_object() const { return k == kind::object; }

    bool               as_bool() const   { return b; }
    double             as_number() const { return num; }
    const std::string& as_string() const { return str; }

    // Elements of an array (empty for anything else).
    const std::vector<json_value>& items() const { return arr; }
    // Members of an object, in document order (empty for anything else).
    const std::vector<std::pair<std::string, json_value>>& members() const { return obj; }

    // Member by key, or nullptr. The first one wins if a key repeats.
    const json_value* find(const std::string& key) const {
        for (const auto& m : obj)
            if (m.first == key) return &m.second;
        return nullptr;
    }

    // Convenience lookups with a fallback for missing or mistyped members.
    double number_or(const std::string& key, double fallback) const {
        const json_value* v = find(key);
        return v && v->is_number() ? v->num : fallback;
    }
    std::string string_or(const std::string& key, const std::string& fallback = "") const {
        const json_value* v = find(key);
        return v && v->is_string() ? v->str : fallback;
    }

    // Parses a whole document. On failure returns false, with the byte offset of the problem.
    static bool parse(const std::string& text, json_value& out, size_t* error_at = nullptr) {
        parser p{text.data(), text.data() + text.size(), text.data()};
        out = json_value();
        bool ok = p.value(out, 0);
        if (ok) {
            p.skip_space();
            ok = p.at == p.end;  // Nothing may follow the document
        }
        if (!ok && error_at) *error_at = size_t(p.at - p.begin);
        return ok;
    }

  private:
    kind k = kind::null;
    bool b = false;
    double num = 0;
    std::string str;
    std::vector<json_value> arr;
    std::vector<std::pair<std::string, json_value>> obj;

    struct parser {
        const char* at;
        const char* end;
        const char* begin;

        static constexpr int max_depth = 256;  // Malicious nesting must not overflow the stack

        void skip_space() {
            while (at < end && (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r')) at++;
        }

        bool literal(const char* word) {
            const char* p = at;
            for (; *word; word++, p++)
                if (p >= end || *p != *word) return false;
            at = p;
            return true;
        }

        bool value(json_value& v, int depth) {
            if (depth > max_depth) return false;
            skip_space();
            if (at >= end) return false;
            switch (*at) {
                case '{': return object(v, depth);
                case '[': return array(v, depth);
                case '"': v.k = kind::string; return string(v.str);
                case 't': v.k = kind::boolean; v.b = true;  return literal("true");
                case 'f': v.k = kind::boolean; v.b = false; return literal("false");
                case 'n': v.k = kind::null; return literal("null");
                default:  return number(v);
            }
        }

        bool number(json_value& v) {
            const char* start = at;
            if (at < end && *at == '-') at++;
            if (at >= end || *at < '0' || *at > '9') return false;
            while (at < end && ((*at >= '0' && *at <= '9') || *at == '.' || *at == 'e' ||
                                *at == 'E' || *at == '+' || *at == '-'))
                at++;
            // strtod needs a terminated string; numbers are short, so copy.
            const std::string digits(start, at);
            char* stop = nullptr;
            v.num = std::strtod(digits.c_str(), &stop);
            v.k = kind::number;
            return stop == digits.c_str() + digits.size();
        }

        static void append_utf8(std::string& s, uint32_t c) {
            if (c < 0x80) {
                s += char(c);
            } else if (c < 0x800) {
                s += char(0xC0 | (c >> 6));
                s += char(0x80 | (c & 0x3F));
            } else if (c < 0x10000) {
                s += char(0xE0 | (c >> 12));
                s += char(0x80 | ((c >> 6) & 0x3F));
                s += char(0x80 | (c & 0x3F));
            } else {
                s += char(0xF0 | (c >> 18));
                s += char(0x80 | ((c >> 12) & 0x3F));
                s += char(0x80 | ((c >> 6) & 0x3F));
                s += char(0x80 | (c & 0x3F));
            }
        }

        bool hex4(uint32_t& out) {
            if (end - at < 4) return false;
            out = 0;
            for (int i = 0; i < 4; i++, at++) {
                const char c = *at;
                out <<= 4;
                if (c >= '0' && c <= '9')      out |= uint32_t(c - '0');
                else if (c >= 'a' && c <= 'f') out |= uint32_t(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') out |= uint32_t(c - 'A' + 10);
                else return false;
            }
            return true;
        }

        bool string(std::string& s) {
            at++;  // Opening quote
            s.clear();
            while (at < end) {
                const char c = *at++;
                if (c == '"') return true;
                if (static_cast<unsigned char>(c) < 0x20) return false;  // Raw control character
                if (c != '\\') { s += c; continue; }
                if (at >= end) return false;
                switch (*at++) {
                    case '"':  s += '"';  break;
                    case '\\': s += '\\'; break;
                    case '/':  s += '/';  break;
                    case 'b':  s += '\b'; break;
                    case 'f':  s += '\f'; break;
                    case 'n':  s += '\n'; break;
                    case 'r':  s += '\r'; break;
                    case 't':  s += '\t'; break;
                    case 'u': {
                        uint32_t c1;
                        if (!hex4(c1)) return false;
                        // A UTF-16 surrogate pair spells one character beyond the BMP.
                        if (c1 >= 0xD800 && c1 <= 0xDBFF && end - at >= 6 && at[0] == '\\' &&
                            at[1] == 'u') {
                            const char* save = at;
                            at += 2;
                            uint32_t c2;
                            if (hex4(c2) && c2 >= 0xDC00 && c2 <= 0xDFFF)
                                c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                            else
                                at = save;
                        }
                        append_utf8(s, c1);
                        break;
                    }
                    default: return false;
                }
            }
            return false;  // Ran off the end inside a string
        }

        bool array(json_value& v, int depth) {
            at++;
            v.k = kind::array;
            skip_space();
            if (at < end && *at == ']') { at++; return true; }
            while (true) {
                v.arr.emplace_back();
                if (!value(v.arr.back(), depth + 1)) return false;
                skip_space();
                if (at >= end) return false;
                if (*at == ',') { at++; continue; }
                if (*at == ']') { at++; return true; }
                return false;
            }
        }

        bool object(json_value& v, int depth) {
            at++;
            v.k = kind::object;
            skip_space();
            if (at < end && *at == '}') { at++; return true; }
            while (true) {
                skip_space();
                if (at >= end || *at != '"') return false;
                std::string key;
                if (!string(key)) return false;
                skip_space();
                if (at >= end || *at != ':') return false;
                at++;
                v.obj.emplace_back(std::move(key), json_value());
                if (!value(v.obj.back().second, depth + 1)) return false;
                skip_space();
                if (at >= end) return false;
                if (*at == ',') { at++; continue; }
                if (*at == '}') { at++; return true; }
                return false;
            }
        }
    };
};

#endif
