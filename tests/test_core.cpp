// Smoke tests for src/core.hpp. Runs on the Windows runner in CI
// (and on any Linux/macOS box with a C++17 compiler).
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../src/core.hpp"

using namespace tfcore;

static int g_failures = 0;
#define CHECK(cond, msg)                                                \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__); \
            ++g_failures;                                               \
        } else {                                                        \
            std::printf("ok:   %s\n", msg);                             \
        }                                                               \
    } while (0)

int main() {
    // --- Pattern parsing ---
    Pattern p;
    CHECK(ParsePattern("48 8B 05 ?? ?? ?? ?? 48 85 C0", p), "parse pattern with ?? wildcards");
    CHECK(p.Size() == 10, "pattern has 10 tokens");
    CHECK(p.mask[0] == 1 && p.mask[3] == 0 && p.mask[9] == 1, "wildcard mask positions");
    CHECK(p.bytes[0] == 0x48 && p.bytes[1] == 0x8B && p.bytes[9] == 0xC0, "pattern byte values");

    Pattern bad;
    CHECK(!ParsePattern("48 ZZ 05", bad), "invalid token rejected");
    CHECK(!ParsePattern("", bad), "empty pattern rejected");
    CHECK(ParsePattern("c3", p) && p.bytes[0] == 0xC3, "lowercase single byte parses");

    // --- Pattern matching in a synthetic buffer (simulates a module scan) ---
    std::vector<uint8_t> buf(256, 0x90);
    const uint8_t needle[] = {0x48, 0x8B, 0x05, 0xAA, 0xBB, 0xCC, 0xDD, 0x48, 0x85, 0xC0};
    std::memcpy(buf.data() + 100, needle, sizeof(needle));
    std::memcpy(buf.data() + 200, needle, sizeof(needle));
    Pattern wild;
    ParsePattern("48 8B 05 ?? ?? ?? ?? 48 85 C0", wild);
    auto hits = FindPattern(buf.data(), buf.size(), wild);
    CHECK(hits.size() == 2 && hits[0] == 100 && hits[1] == 200, "wildcard pattern finds both copies");
    Pattern exact;
    ParsePattern("48 8B 05 AA BB CC DD 48 85 C0", exact);
    CHECK(FindPattern(buf.data(), buf.size(), exact).size() == 2, "exact pattern finds both copies");
    Pattern missing;
    ParsePattern("DE AD BE EF", missing);
    CHECK(FindPattern(buf.data(), buf.size(), missing).empty(), "absent pattern finds nothing");
    Pattern leadingWild;
    ParsePattern("?? 8B 05", leadingWild);
    CHECK(!FindPattern(buf.data(), buf.size(), leadingWild).empty(), "leading wildcard still matches");

    // --- Value encode/decode round-trips ---
    uint8_t cell[8] = {0};
    WriteValue(cell, ValueType::Float, 100.0, 0);
    CHECK(std::fabs(ReadAsDouble(cell, ValueType::Float) - 100.0) < 1e-6, "float 100 round-trip");
    WriteValue(cell, ValueType::Int32, 0, -42);
    CHECK(ReadAsInt(cell, ValueType::Int32) == -42, "int32 -42 round-trip");
    WriteValue(cell, ValueType::Double, 3.5, 0);
    CHECK(std::fabs(ReadAsDouble(cell, ValueType::Double) - 3.5) < 1e-9, "double 3.5 round-trip");
    WriteValue(cell, ValueType::Int64, 0, 5000000000LL);
    CHECK(ReadAsInt(cell, ValueType::Int64) == 5000000000LL, "int64 round-trip");
    CHECK(ValueSize(ValueType::Float) == 4 && ValueSize(ValueType::Int64) == 8, "value sizes");
    WriteValue(cell, ValueType::Byte, 0, 1);
    CHECK(ReadAsInt(cell, ValueType::Byte) == 1 && ValueSize(ValueType::Byte) == 1, "byte bool true round-trip");
    WriteValue(cell, ValueType::Byte, 0, 0);
    CHECK(ReadAsInt(cell, ValueType::Byte) == 0, "byte bool false round-trip");
    WriteValue(cell, ValueType::Byte, 200, 200);
    CHECK(ReadAsInt(cell, ValueType::Byte) == 200, "byte 200 round-trip");

    // --- Finder comparisons ---
    CHECK(CompareFloat(100.0, 0, 100.0, ScanMode::Exact), "float exact match");
    CHECK(!CompareFloat(99.0, 0, 100.0, ScanMode::Exact), "float exact mismatch");
    CHECK(CompareFloat(80.0, 100.0, 0, ScanMode::Decreased), "float decreased (took damage)");
    CHECK(CompareFloat(120.0, 100.0, 0, ScanMode::Increased), "float increased");
    CHECK(CompareFloat(100.0, 100.0, 0, ScanMode::Unchanged), "float unchanged");
    CHECK(CompareFloat(90.0, 100.0, 10.0, ScanMode::DecreasedBy), "float decreased by operand");
    CHECK(CompareInt(90, 100, 10, ScanMode::DecreasedBy), "int decreased by operand");
    CHECK(CompareInt(7, 7, 0, ScanMode::Unchanged), "int unchanged");
    CHECK(!CompareInt(7, 8, 0, ScanMode::Unchanged), "int changed detected");

    // --- Fly altitude stepping / clamping ---
    CHECK(std::fabs(StepFlyAltitude(100.0, true, false, 10.0, 0.5) - 105.0) < 1e-9, "fly up steps altitude");
    CHECK(std::fabs(StepFlyAltitude(100.0, false, true, 10.0, 0.5) - 95.0) < 1e-9, "fly down steps altitude");
    CHECK(std::fabs(StepFlyAltitude(100.0, false, false, 10.0, 0.5) - 100.0) < 1e-9, "fly hover holds altitude");
    CHECK(std::fabs(StepFlyAltitude(100.0, true, true, 10.0, 0.5) - 100.0) < 1e-9, "fly up+down cancels");
    CHECK(ClampFlyAltitude(99999.0) == 5000.0, "fly altitude clamped high");
    CHECK(ClampFlyAltitude(-99999.0) == -1000.0, "fly altitude clamped low");
    CHECK(std::fabs(StepFlyAltitude(4999.0, true, false, 10.0, 1.0) - 5000.0) < 1e-9, "fly step clamped at ceiling");

    // --- Text helpers ---
    bool ok = false;
    CHECK(ParseUnsigned("0x1F90", ok) == 0x1F90 && ok, "hex parse 0x1F90");
    CHECK(ParseSigned("-16", ok) == -16 && ok, "signed parse -16");
    auto offs = ParseOffsetList("0x10, 0x20,30");
    CHECK(offs.size() == 3 && offs[0] == 0x10 && offs[2] == 30, "offset list parse");
    CHECK(Trim("  hi  ") == "hi", "trim");

    ValueType vt;
    CHECK(ParseValueType("FLOAT", vt) && vt == ValueType::Float, "type parse case-insensitive");
    CHECK(ParseValueType("byte", vt) && vt == ValueType::Byte, "type parse byte");
    CHECK(ParseValueType("bool", vt) && vt == ValueType::Byte, "type parse bool as byte");
    CHECK(!ParseValueType("bogus", vt), "bogus type rejected");

    if (g_failures == 0) {
        std::printf("\nALL TESTS PASSED\n");
        return 0;
    }
    std::printf("\n%d FAILURES\n", g_failures);
    return 1;
}
