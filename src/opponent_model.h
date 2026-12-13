#pragma once
#include "types.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct OpponentMoveStat {
    Move move = NULL_MOVE;
    uint32_t count = 0;
};

class OpponentModel {
public:
    OpponentModel();
    void setName(const std::string& name);
    const std::string& name() const { return name_; }
    void recordMove(uint64_t positionHash, Move move);
    bool mostCommonMove(uint64_t positionHash, Move& move,
                        uint32_t& count, uint32_t& total) const;
    bool save() const;

private:
    std::string name_ = "default";
    std::unordered_map<uint64_t, std::vector<OpponentMoveStat>> positions_;
    std::string profilePath() const;
    void load();
};

extern OpponentModel Opponent;
