#pragma once
#include "board.h"
#include <filesystem>
#include <string>
#include <vector>

class PgnRecorder {
public:
    void setOutputDirectory(const std::filesystem::path& directory);
    void setPlayers(const std::string& white, const std::string& black);
    void reset(const std::string& startFen);
    void append(const Board& before, Move move);
    void setResult(const std::string& result);
    void saveActive() const;
    void finish();
    bool hasMoves() const { return !sanMoves_.empty(); }

private:
    std::string startFen_;
    std::string result_ = "*";
    std::string whiteName_ = "White";
    std::string blackName_ = "Black";
    std::vector<std::string> sanMoves_;
    std::filesystem::path outputDirectory_ = "games";
    std::filesystem::path activePath_ = "games/active-game.pgn";
    std::filesystem::path rawDirectory_ = "games/raw";
    std::string makePgn() const;
};

extern PgnRecorder GameRecorder;
