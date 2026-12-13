# Rascall UCI Tournament Runner

Runs round-robin matches between the Rascall executables in the Release directory and any additional UCI engines you register. It saves PGNs, per-move data, and standings. It does **not** train or modify an engine.

## Requirements

- Python 3.10+
- `python-chess`
- Working UCI engine executables

From the repository root in PowerShell:

```powershell
py -m pip install -r tools/tournament/requirements.txt
cmake --build .\build-msvc --config Release --parallel
```

## Automatic Rascall discovery

By default, the runner scans:

`build-msvc\Release\`

It automatically registers executables matching `rascall-v*.exe`, for example:

- `rascall-v4.exe`
- `rascall-v4-baseline.exe`
- Future versioned builds such as `rascall-v5.exe`

Test executables such as `rascall-see-tests.exe` are not included. Other files and folders are ignored.

Keep each engine's required runtime files available in its expected working directory. For the current Rascall builds, the runner launches executables with the repository root as their working directory, so files such as `book.bin` and weight files are resolved consistently. The tournament disables supported book and opponent-model options. Pondering is left to `python-chess`, which manages that UCI option automatically. Each engine gets up to 60 seconds to complete its UCI startup handshake by default; increase this with `--startup-timeout` if an engine needs longer to initialize.

To scan another folder:

```powershell
py tools/tournament/run_tournament.py --release-dir .\some-other-release
```

List detected engines:

```powershell
py tools/tournament/run_tournament.py --list-engines
```

## Add other engines

You can add Stockfish or other UCI engines by path:

```powershell
py tools/tournament/run_tournament.py --engine "Stockfish=C:\path\to\stockfish.exe"
```

You can also register several engines using `--engine NAME=PATH`, or supply a local JSON file with `--engine-config .\my-engines.json`. Machine-specific config files should not be committed.

## First smoke tournament

Start small:

```powershell
py tools/tournament/run_tournament.py --games-per-pair 4 --tc 30 --inc 0 --seed 20261213 --startup-timeout 60
```

The number of games per pairing must be even. Each pair of games uses the **same starting position**, with colors reversed in the second game. The same seeded opening suite is reused for every engine pairing. This makes comparisons fairer than generating a different random opening for each game.

Defaults are 20 games per pairing at 180+5. For strength testing, keep the time control, seed, release directory, and opening PGN fixed across runs. Four games are only a smoke test, not a meaningful strength estimate.

## Opening suite

Without an opening PGN, the runner generates a deterministic suite of random legal positions using `--seed` and `--opening-plies`.

For a curated opening suite:

```powershell
py tools/tournament/run_tournament.py --opening-pgn .\openings.pgn --opening-plies 12
```

Keep the PGN file fixed when comparing versions. The runner samples usable positions from it once per tournament and reuses them for every pairing.

## Results

Each run creates a timestamped folder entry under `tournaments\results\`:

- `tournament-*.pgn`: games, with move comments containing reported depth, evaluation, and principal variation.
- `results-*.csv`: wins, draws, losses, points, and score percentage per engine.
- `moves-*.jsonl`: pre-move FEN, move, depth, evaluation, and PV for each move.

The runner saves completed games if interrupted with Ctrl+C.

## Interpreting results

- Alternate colors and use the same opening suite.
- Run enough games. Small samples have substantial uncertainty.
- Keep a separate opening suite for final validation so tuning does not overfit the tournament openings.
- Stockfish is a useful reference opponent, not ground truth for every position.
- Engine centipawn scores are not necessarily calibrated the same way, so compare game outcomes rather than raw evaluations.
- A tournament result is evidence, not proof, of a small strength improvement. Repeat important comparisons and report uncertainty.
