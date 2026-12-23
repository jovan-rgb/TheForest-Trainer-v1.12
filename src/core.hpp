// core.hpp - Platform-independent logic for TheForest Trainer v1.12
// AOB pattern parsing/matching, value encode/decode, and Value-Finder
// comparisons. Kept free of Win32 so it can be unit-tested on any OS
// (linux runners / GitHub Actions) and reused by the Windows GUI in main.cpp.
#pragma once

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace tfcore {

enum class ValueType { Float, Double, Int32, UInt32, Int64, Byte };

inline size_t ValueSize(ValueType t) {
    switch (t) {
        case ValueType::Float:  return 4;
        case ValueType::Double: return 8;
        case ValueType::Int32:  return 4;
        case ValueType::UInt32: return 4;
        case ValueType::Int64:  return 8;
        case ValueType::Byte:   return 1;
    }
    return 4;
}

inline const char* ValueTypeName(ValueType t) {
    switch (t) {
        case ValueType::Float:  return "float";
        case ValueType::Double: return "double";
        case ValueType::Int32:  return "int32";
        case ValueType::UInt32: return "uint32";
        case ValueType::Int64:  return "int64";
        case ValueType::Byte:   return "byte";
    }
    return "float";
}

inline bool ParseValueType(const std::string& s, ValueType& out) {
    std::string v;
    for (char c : s) v.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    if (v == "float" || v == "single")   { out = ValueType::Float;  return true; }
    if (v == "double")                   { out = ValueType::Double; return true; }
    if (v == "int32" || v == "int")      { out = ValueType::Int32;  return true; }
    if (v == "uint32" || v == "uint")    { out = ValueType::UInt32; return true; }
    if (v == "int64" || v == "long")     { out = ValueType::Int64;  return true; }
    if (v == "byte" || v == "bool" || v == "uint8") { out = ValueType::Byte; return true; }
    return false;
}

// ---------- AOB pattern ----------
// Pattern text: hex bytes separated by whitespace, "?" / "??" = wildcard.
// Example: "48 8B 05 ?? ?? ?? ?? 48 85 C0"
struct Pattern {
    std::vector<uint8_t> bytes;
    std::vector<uint8_t> mask;  // 1 = byte must match, 0 = wildcard
    bool Empty() const { return bytes.empty(); }
    size_t Size() const { return bytes.size(); }
};

inline int HexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

inline bool ParsePattern(const std::string& text, Pattern& out) {
    out.bytes.clear();
    out.mask.clear();
    size_t i = 0;
    const size_t n = text.size();
    while (i < n) {
        while (i < n && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        if (i >= n) break;
        size_t start = i;
        while (i < n && !std::isspace(static_cast<unsigned char>(text[i]))) ++i;
        std::string tok = text.substr(start, i - start);
        // Strip an optional trailing comma some people paste from CE.
        if (!tok.empty() && tok.back() == ',') tok.pop_back();
        if (tok == "?" || tok == "??" || tok == "*" || tok == "xx" || tok == "XX") {
            out.bytes.push_back(0);
            out.mask.push_back(0);
        } else if (tok.size() == 2 && HexVal(tok[0]) >= 0 && HexVal(tok[1]) >= 0) {
            out.bytes.push_back(static_cast<uint8_t>(HexVal(tok[0]) * 16 + HexVal(tok[1])));
            out.mask.push_back(1);
        } else {
            out.bytes.clear();
            out.mask.clear();
            return false;
        }
    }
    return !out.bytes.empty();
}

// Find all (up to maxResults) offsets of pat in [data, data+size).
inline std::vector<size_t> FindPattern(const uint8_t* data, size_t size,
                                       const Pattern& pat, size_t maxResults = 16) {
    std::vector<size_t> hits;
    if (!data || pat.Empty() || size < pat.Size()) return hits;
    // Anchor on the first non-wildcard byte for a cheap skip.
    size_t anchor = 0;
    while (anchor < pat.Size() && pat.mask[anchor] == 0) ++anchor;
    const size_t lastStart = size - pat.Size();
    for (size_t s = 0; s <= lastStart; ++s) {
        if (anchor < pat.Size() && data[s + anchor] != pat.bytes[anchor]) continue;
        bool ok = true;
        for (size_t k = 0; k < pat.Size(); ++k) {
            if (pat.mask[k] && data[s + k] != pat.bytes[k]) { ok = false; break; }
        }
        if (ok) {
            hits.push_back(s);
            if (hits.size() >= maxResults) break;
        }
    }
    return hits;
}

// ---------- Value encode / decode on a raw buffer ----------
inline double ReadAsDouble(const uint8_t* p, ValueType t) {
    switch (t) {
        case ValueType::Float:  { float v;  std::memcpy(&v, p, 4); return v; }
        case ValueType::Double: { double v; std::memcpy(&v, p, 8); return v; }
        case ValueType::Int32:  { int32_t v;  std::memcpy(&v, p, 4); return static_cast<double>(v); }
        case ValueType::UInt32: { uint32_t v; std::memcpy(&v, p, 4); return static_cast<double>(v); }
        case ValueType::Int64:  { int64_t v;  std::memcpy(&v, p, 8); return static_cast<double>(v); }
        case ValueType::Byte:   { return static_cast<double>(p[0]); }
    }
    return 0.0;
}

inline int64_t ReadAsInt(const uint8_t* p, ValueType t) {
    // For Float/Double this returns the bit pattern sign-extended via double
    // rounding is lossy; callers compare floats through ReadAsDouble instead.
    switch (t) {
        case ValueType::Float:  { float v;  std::memcpy(&v, p, 4); return static_cast<int64_t>(v); }
        case ValueType::Double: { double v; std::memcpy(&v, p, 8); return static_cast<int64_t>(v); }
        case ValueType::Int32:  { int32_t v;  std::memcpy(&v, p, 4); return v; }
        case ValueType::UInt32: { uint32_t v; std::memcpy(&v, p, 4); return static_cast<int64_t>(v); }
        case ValueType::Int64:  { int64_t v;  std::memcpy(&v, p, 8); return v; }
        case ValueType::Byte:   { return static_cast<int64_t>(p[0]); }
    }
    return 0;
}

inline void WriteValue(uint8_t* p, ValueType t, double dval, int64_t ival) {
    switch (t) {
        case ValueType::Float:  { float v = static_cast<float>(dval); std::memcpy(p, &v, 4); break; }
        case ValueType::Double: { double v = dval; std::memcpy(p, &v, 8); break; }
        case ValueType::Int32:  { int32_t v = static_cast<int32_t>(ival); std::memcpy(p, &v, 4); break; }
        case ValueType::UInt32: { uint32_t v = static_cast<uint32_t>(ival); std::memcpy(p, &v, 4); break; }
        case ValueType::Int64:  { int64_t v = ival; std::memcpy(p, &v, 8); break; }
        case ValueType::Byte:   { p[0] = static_cast<uint8_t>(ival != 0 ? ival : static_cast<int64_t>(dval)); break; }
    }
}

inline bool IsFloatType(ValueType t) {
    return t == ValueType::Float || t == ValueType::Double;
}

// ---------- Value-Finder comparisons (Cheat-Engine style) ----------
enum class ScanMode {
    Exact,        // current == operand
    Changed,      // current != previous scan value
    Unchanged,    // current == previous scan value
    Increased,    // current > previous
    Decreased,    // current < previous
    IncreasedBy,  // current == previous + operand
    DecreasedBy   // current == previous - operand
};

inline const char* ScanModeName(ScanMode m) {
    switch (m) {
        case ScanMode::Exact:       return "Exact value";
        case ScanMode::Changed:     return "Changed";
        case ScanMode::Unchanged:   return "Unchanged";
        case ScanMode::Increased:   return "Increased";
        case ScanMode::Decreased:   return "Decreased";
        case ScanMode::IncreasedBy: return "Increased by";
        case ScanMode::DecreasedBy: return "Decreased by";
    }
    return "Exact value";
}

inline bool FloatNear(double a, double b, double eps) {
    return std::fabs(a - b) <= eps;
}

// prev/operand are only consulted for relative modes.
inline bool CompareFloat(double cur, double prev, double operand, ScanMode mode, double eps = 0.001) {
    switch (mode) {
        case ScanMode::Exact:       return FloatNear(cur, operand, eps);
        case ScanMode::Changed:     return !FloatNear(cur, prev, eps);
        case ScanMode::Unchanged:   return FloatNear(cur, prev, eps);
        case ScanMode::Increased:   return cur > prev + eps;
        case ScanMode::Decreased:   return cur < prev - eps;
        case ScanMode::IncreasedBy: return FloatNear(cur, prev + operand, eps);
        case ScanMode::DecreasedBy: return FloatNear(cur, prev - operand, eps);
    }
    return false;
}

inline bool CompareInt(int64_t cur, int64_t prev, int64_t operand, ScanMode mode) {
    switch (mode) {
        case ScanMode::Exact:       return cur == operand;
        case ScanMode::Changed:     return cur != prev;
        case ScanMode::Unchanged:   return cur == prev;
        case ScanMode::Increased:   return cur > prev;
        case ScanMode::Decreased:   return cur < prev;
        case ScanMode::IncreasedBy: return cur == prev + operand;
        case ScanMode::DecreasedBy: return cur == prev - operand;
    }
    return false;
}

// ---------- Fly mode ----------
// Altitude is stepped in trainer space, then written to the player-Y float.
// Clamped so a wrong/stale address can never be written a absurd height.
inline double ClampFlyAltitude(double y) {
    if (y < -1000.0) return -1000.0;
    if (y > 5000.0) return 5000.0;
    return y;
}

inline double StepFlyAltitude(double y, bool up, bool down, double speed,
                              double dtSeconds) {
    if (dtSeconds < 0.0 || speed < 0.0) dtSeconds = 0.0;
    if (up && !down) y += speed * dtSeconds;
    if (down && !up) y -= speed * dtSeconds;
    return ClampFlyAltitude(y);
}

// ---------- Small text helpers ----------
inline uint64_t ParseUnsigned(const std::string& s, bool& ok) {
    ok = false;
    if (s.empty()) return 0;
    try {
        size_t pos = 0;
        unsigned long long v = std::stoull(s, &pos, 0);  // base 0: 0x.. or decimal
        ok = (pos == s.size());
        return static_cast<uint64_t>(v);
    } catch (...) {
        return 0;
    }
}

inline int64_t ParseSigned(const std::string& s, bool& ok) {
    ok = false;
    if (s.empty()) return 0;
    try {
        size_t pos = 0;
        long long v = std::stoll(s, &pos, 0);
        ok = (pos == s.size());
        return static_cast<int64_t>(v);
    } catch (...) {
        return 0;
    }
}

// Split "0x10,0x20, 30" -> {0x10, 0x20, 30}; invalid tokens are skipped.
inline std::vector<uint64_t> ParseOffsetList(const std::string& s) {
    std::vector<uint64_t> out;
    size_t i = 0;
    const size_t n = s.size();
    while (i < n) {
        while (i < n && (std::isspace(static_cast<unsigned char>(s[i])) || s[i] == ',')) ++i;
        if (i >= n) break;
        size_t start = i;
        while (i < n && s[i] != ',' && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
        bool ok = false;
        uint64_t v = ParseUnsigned(s.substr(start, i - start), ok);
        if (ok) out.push_back(v);
    }
    return out;
}

inline std::string Trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

}  // namespace tfcore
