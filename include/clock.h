#pragma once
#include <algorithm>

// caller musi trzymać ctx_mutex – te funkcje nie są atomowe
inline int lamport_clock = 0;
inline int my_pid        = 0;

inline int  clock_tick()              { return ++lamport_clock; }
inline void clock_update(int recv_ts) { lamport_clock = std::max(lamport_clock, recv_ts) + 1; }
inline int  clock_get()               { return lamport_clock; }
