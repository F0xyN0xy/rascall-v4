#include "opponent_model.h"
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

OpponentModel Opponent;

OpponentModel::OpponentModel() {
    load();
}

std::string OpponentModel::profilePath() const {
    return (std::filesystem::path("opponents") / (name_ + ".profile")).string();
}

void OpponentModel::setName(const std::string& name) {
    std::string safe;
    for (unsigned char ch : name) {
        if (std::isalnum(ch) || ch == '-' || ch == '_')
            safe += char(ch);
        else if (std::isspace(ch) && !safe.empty() && safe.back() != '_')
            safe += '_';
        if (safe.size() >= 48) break;
    }
    while (!safe.empty() && safe.back() == '_') safe.pop_back();
    if (safe.empty()) safe = "default";
    if (safe == name_) {
        if (positions_.empty()) load();
        return;
    }

    save();
    name_ = safe;
    positions_.clear();
    load();
}

void OpponentModel::load() {
    std::ifstream file(profilePath());
    if (!file) return;

    std::string magic;
    int version = 0;
    if (!(file >> magic >> version) ||
        magic != "RASCALL_OPPONENT_PROFILE" || version != 1)
        return;

    uint64_t hash = 0;
    uint32_t move = 0, count = 0;
    while (file >> std::hex >> hash >> std::dec >> move >> count) {
        if (move == NULL_MOVE || count == 0) continue;
        auto& moves = positions_[hash];
        auto it = std::find_if(moves.begin(), moves.end(),
            [move](const OpponentMoveStat& item) { return item.move == move; });
        if (it == moves.end()) moves.push_back({Move(move), count});
        else it->count += count;
    }
}

void OpponentModel::recordMove(uint64_t positionHash, Move move) {
    if (move == NULL_MOVE) return;
    auto& moves = positions_[positionHash];
    auto it = std::find_if(moves.begin(), moves.end(),
        [move](const OpponentMoveStat& item) { return item.move == move; });
    if (it == moves.end()) moves.push_back({move, 1});
    else if (it->count < 1000000) ++it->count;
}

bool OpponentModel::mostCommonMove(uint64_t positionHash, Move& move,
                                   uint32_t& count, uint32_t& total) const {
    const auto found = positions_.find(positionHash);
    if (found == positions_.end() || found->second.empty()) return false;

    const OpponentMoveStat* best = nullptr;
    total = 0;
    for (const auto& item : found->second) {
        total += item.count;
        if (!best || item.count > best->count) best = &item;
    }
    if (!best || total == 0) return false;
    move = best->move;
    count = best->count;
    return true;
}

bool OpponentModel::save() const {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories("opponents", ec);
    if (ec) return false;

    const fs::path target(profilePath());
    const fs::path temporary = target.string() + ".tmp";
    {
        std::ofstream file(temporary, std::ios::trunc);
        if (!file) return false;
        file << "RASCALL_OPPONENT_PROFILE 1\n";
        for (const auto& [hash, moves] : positions_) {
            for (const auto& item : moves)
                file << std::hex << hash << std::dec << ' '
                     << item.move << ' ' << item.count << '\n';
        }
        file.flush();
        if (!file) return false;
    }

    fs::remove(target, ec);
    ec.clear();
    fs::rename(temporary, target, ec);
    if (ec) {
        fs::remove(temporary, ec);
        return false;
    }
    return true;
}
