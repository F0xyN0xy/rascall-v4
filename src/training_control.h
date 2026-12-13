#pragma once

#include <csignal>

// Set by the console signal handler. sig_atomic_t is intended for this use.
extern volatile std::sig_atomic_t g_trainingStopRequested;

inline bool trainingStopRequested() {
    return g_trainingStopRequested != 0;
}
