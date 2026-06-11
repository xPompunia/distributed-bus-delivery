#pragma once
#include <algorithm>

// the caller must hold ctx_mutex - these functions are not atomic
inline int lamport_clock = 0;
inline int my_pid        = 0;

inline int  clock_tick()              { return ++lamport_clock; }
inline void clock_update(int recv_ts) { lamport_clock = std::max(lamport_clock, recv_ts) + 1; }
inline int  clock_get()               { return lamport_clock; }
