#pragma once
// Minimal JSON reader for glTF headers and bag-server replies.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace bwgf {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    double number = 0.0;
    std::string string;
    std::vector<Json> items;
    std::map<std::string, Json> members;

    static Json Parse(const std::string& text) {
        Parser p{text};
        Json v = p.Value(0);
        p.Space();
        if (p.at != text.size()) p.Fail();
        return v;
    }
    // Missing members and out-of-range items read as null.
    const Json& operator[](const std::string& key) const {
        const auto it = members.find(key);
        return it == members.end() ? Null() : it->second;
    }
    const Json& operator[](size_t i) const { return i < items.size() ? items[i] : Null(); }
    bool Has(const std::string& key) const { return members.count(key) != 0; }
    explicit operator bool() const { return type != Type::Null; }
    size_t Size() const { return items.size(); }
    double Num(double fallback = 0.0) const { return type == Type::Number ? number : fallback; }
    // A non-negative whole number, as used for every glTF index, count and offset.
    size_t Index(size_t fallback = 0) const {
        if (type == Type::Null) return fallback;
        if (type != Type::Number || number < 0.0 || number > 9e15 || number != static_cast<double>(static_cast<size_t>(number))) {
            throw std::runtime_error("expected a whole number in JSON");
        }
        return static_cast<size_t>(number);
    }

    std::string Dump() const {
        switch (type) {
            case Type::Null: return "null";
            case Type::Bool: return number != 0.0 ? "true" : "false";
            case Type::String: return Quote(string);
            case Type::Number: {
                char buf[40];
                std::snprintf(buf, sizeof buf, "%.17g", number);
                for (char* c = buf; *c; ++c) if (*c == ',') *c = '.';  // some locales
                return buf;
            }
            case Type::Array: {
                std::string s = "[";
                for (size_t i = 0; i < items.size(); ++i) s += (i ? "," : "") + items[i].Dump();
                return s + "]";
            }
            case Type::Object: {
                std::string s = "{";
                for (const auto& [k, v] : members) s += (s.size() > 1 ? "," : "") + Quote(k) + ":" + v.Dump();
                return s + "}";
            }
        }
        return "null";
    }

    static Json String(const std::string& s) { Json j; j.type = Type::String; j.string = s; return j; }
    static Json Number(double n) { Json j; j.type = Type::Number; j.number = n; return j; }

    static std::string Quote(const std::string& s) {
        static const char* hex = "0123456789abcdef";
        std::string out = "\"";
        for (const char ch : s) {
            const auto c = static_cast<unsigned char>(ch);
            if (ch == '"' || ch == '\\') { out += '\\'; out += ch; }
            else if (c < 0x20) { out += "\\u00"; out += hex[c >> 4]; out += hex[c & 15]; }
            else out += ch;
        }
        return out + "\"";
    }

private:
    static const Json& Null() { static const Json n; return n; }

    struct Parser {
        const std::string& s;
        size_t at = 0;
        [[noreturn]] void Fail() const { throw std::runtime_error("invalid JSON at byte " + std::to_string(at)); }
        void Space() { while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) ++at; }
        bool Take(char c) { Space(); if (at < s.size() && s[at] == c) { ++at; return true; } return false; }
        void Need(char c) { if (!Take(c)) Fail(); }
        bool Word(const char* w) {
            const std::string t(w);
            if (s.compare(at, t.size(), t) != 0) return false;
            at += t.size();
            return true;
        }
        Json Value(int depth) {
            if (depth > 200) Fail();
            Space();
            if (at >= s.size()) Fail();
            Json v;
            if (Take('{')) {
                v.type = Type::Object;
                if (Take('}')) return v;
                do { Space(); std::string k = Str(); Need(':'); v.members[k] = Value(depth + 1); } while (Take(','));
                Need('}');
            } else if (Take('[')) {
                v.type = Type::Array;
                if (Take(']')) return v;
                do v.items.push_back(Value(depth + 1)); while (Take(','));
                Need(']');
            } else if (s[at] == '"') {
                v.type = Type::String;
                v.string = Str();
            } else if (Word("true")) { v.type = Type::Bool; v.number = 1; }
            else if (Word("false")) { v.type = Type::Bool; }
            else if (Word("null")) {}
            else {
                if (s[at] != '-' && (s[at] < '0' || s[at] > '9')) Fail();
                char* end = nullptr;
                v.type = Type::Number;
                v.number = std::strtod(s.c_str() + at, &end);
                at = static_cast<size_t>(end - s.c_str());
            }
            return v;
        }
        unsigned Hex4() {
            unsigned c = 0;
            for (int i = 0; i < 4; ++i) {
                if (at >= s.size()) Fail();
                const char h = s[at++];
                c <<= 4;
                if (h >= '0' && h <= '9') c += h - '0';
                else if (h >= 'a' && h <= 'f') c += h - 'a' + 10;
                else if (h >= 'A' && h <= 'F') c += h - 'A' + 10;
                else Fail();
            }
            return c;
        }
        std::string Str() {
            if (at >= s.size() || s[at] != '"') Fail();
            ++at;
            std::string out;
            while (true) {
                if (at >= s.size()) Fail();
                const char c = s[at++];
                if (c == '"') return out;
                if (c != '\\') { out += c; continue; }
                if (at >= s.size()) Fail();
                const char e = s[at++];
                switch (e) {
                    case '"': case '\\': case '/': out += e; break;
                    case 'b': out += '\b'; break;
                    case 'f': out += '\f'; break;
                    case 'n': out += '\n'; break;
                    case 'r': out += '\r'; break;
                    case 't': out += '\t'; break;
                    case 'u': {
                        unsigned cp = Hex4();
                        if (cp >= 0xD800 && cp < 0xDC00 && s.compare(at, 2, "\\u") == 0) {
                            at += 2;
                            cp = 0x10000 + ((cp - 0xD800) << 10) + ((Hex4() - 0xDC00) & 0x3FF);
                        }
                        if (cp < 0x80) out += static_cast<char>(cp);
                        else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 63)); }
                        else if (cp < 0x10000) {
                            out += static_cast<char>(0xE0 | (cp >> 12));
                            out += static_cast<char>(0x80 | ((cp >> 6) & 63));
                            out += static_cast<char>(0x80 | (cp & 63));
                        } else {
                            out += static_cast<char>(0xF0 | (cp >> 18));
                            out += static_cast<char>(0x80 | ((cp >> 12) & 63));
                            out += static_cast<char>(0x80 | ((cp >> 6) & 63));
                            out += static_cast<char>(0x80 | (cp & 63));
                        }
                        break;
                    }
                    default: Fail();
                }
            }
        }
    };
};

} // namespace bwgf
