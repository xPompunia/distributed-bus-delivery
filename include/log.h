#pragma once
#include <cstdio>
#include "config.h"
#include "clock.h"

#define LOG(FORMAT, ...) \
    std::printf("%c[%d;%dm[%d][t%d] " FORMAT "%c[%d;%dm\n", \
           27, 1, 31 + (my_pid % 6), my_pid, clock_get(), \
           ##__VA_ARGS__, \
           27, 0, 37)

#define VLOG(FORMAT, ...) \
    do { \
        if (VERBOSE) { \
            LOG("[V] " FORMAT, ##__VA_ARGS__); \
        } \
    } while(0)
