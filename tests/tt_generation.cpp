#include "tt.h"
#include <iostream>

namespace {
bool expect(bool condition, const char* message) {
    if (!condition) std::cerr << "FAIL: " << message << "\n";
    return condition;
}
}

int main() {
    TranspositionTable table;
    table.resize(1);

    bool passed = true;
    passed &= expect(table.hashfull() == 0, "empty table has zero hashfull");

    // Zero is a valid Zobrist key; emptiness is identified by TT_NONE, not key==0.
    table.store(0, 10, makeMove(A2, A3), 4, TT_EXACT);
    passed &= expect(table.probe(0) != nullptr, "zero-valued key can be stored and probed");
    passed &= expect(table.hashfull() == 1, "zero-valued key counts as occupied");
    table.clear();

    table.store(1, 25, makeMove(A2, A3), 8, TT_EXACT);
    passed &= expect(table.probe(1) != nullptr, "stored key can be probed");
    passed &= expect(table.hashfull() == 1, "one current-generation entry reports one per-mille");

    table.newSearch();
    passed &= expect(table.probe(1) != nullptr, "old-generation entries remain probeable");
    passed &= expect(table.hashfull() == 0, "old-generation entries do not count as current hashfull");

    table.store(2, 30, makeMove(B2, B3), 6, TT_LOWER);
    passed &= expect(table.hashfull() == 1, "new current-generation entry is counted");

    table.clear();
    passed &= expect(table.probe(1) == nullptr, "clear removes old entries");
    passed &= expect(table.hashfull() == 0, "cleared table has zero hashfull");

    if (!passed) return 1;
    std::cout << "All transposition-table generation tests passed.\n";
    return 0;
}
