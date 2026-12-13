#pragma once
#include "types.h"
#include <random>
#include <cstring>
#include <vector>
#include <algorithm>
#include <limits>

// ── Zobrist keys ──────────────────────────────────────────────────────────────
namespace Zobrist {
    extern U64 psq[12][64];   // piece × square
    extern U64 side;           // black to move
    extern U64 castle[16];     // castle rights
    extern U64 ep[8];          // en-passant file

    inline void init() {
        std::mt19937_64 rng(0xDEADBEEFCAFEBABEULL);
        for (auto& a : psq)  for (auto& v : a) v = rng();
        side = rng();
        for (auto& v : castle) v = rng();
        for (auto& v : ep)     v = rng();
    }
}

// ── Transposition table entry ─────────────────────────────────────────────────
enum TTFlag : uint8_t { TT_NONE=0, TT_EXACT, TT_LOWER, TT_UPPER };

struct TTEntry {
    U64     key   = 0;
    int     score = 0;       // Ply-normalized internal score
    Move    move  = NULL_MOVE;
    int8_t  depth = 0;
    TTFlag  flag  = TT_NONE;
    uint16_t age  = 0;       // Search generation used for replacement and hashfull
};

// ── Transposition table (power-of-2 size) ─────────────────────────────────────
class TranspositionTable {
public:
    static constexpr size_t DEFAULT_MB = 64;

    void resize(size_t mb = DEFAULT_MB) {
        mb = std::max<size_t>(1, mb);
        const size_t bytes = mb * 1024 * 1024;
        count_ = std::max<size_t>(1, bytes / sizeof(TTEntry));
        table_.assign(count_, TTEntry{});
        generation_ = 0;
    }

    void clear() { 
        std::fill(table_.begin(), table_.end(), TTEntry{}); 
        generation_ = 0;
    }

    void newSearch() {
        // Clear once on generation wrap so stale entries cannot alias the new age.
        if (generation_ == std::numeric_limits<uint16_t>::max()) {
            clear();
            generation_ = 1;
        } else {
            ++generation_;
        }
    }

    void store(U64 key, int normalizedScore, Move move, int depth, TTFlag flag) {
        if (count_ == 0 || flag == TT_NONE) return;
        TTEntry& e = table_[key % count_];

        // Prefer empty slots, same-key refreshes, deeper entries, or stale generations.
        const bool replace = e.flag == TT_NONE ||
                             e.key == key ||
                             e.depth <= depth ||
                             e.age != generation_;
        if (replace) {
            e = { key, normalizedScore, move,
                  static_cast<int8_t>(std::clamp(depth, -128, 127)),
                  flag, generation_ };
        }
    }

    TTEntry* probe(U64 key) {
        if (count_ == 0) return nullptr;
        TTEntry* e = &table_[key % count_];
        return e->flag != TT_NONE && e->key == key ? e : nullptr;
    }

    // UCI hashfull is per-mille (0..1000), sampled over the first 1000 entries
    // and restricted to entries stored during the current search generation.
    size_t hashfull() const {
        const size_t sample = std::min(count_, size_t(1000));
        if (sample == 0) return 0;

        size_t filled = 0;
        for (size_t i = 0; i < sample; ++i) {
            const TTEntry& entry = table_[i];
            if (entry.flag != TT_NONE && entry.age == generation_)
                ++filled;
        }
        return filled * 1000 / sample;
    }

private:
    std::vector<TTEntry> table_;
    size_t count_ = 0;
    uint16_t generation_ = 0;
};

extern TranspositionTable TT;