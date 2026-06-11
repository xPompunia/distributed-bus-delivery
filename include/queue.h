#pragma once
#include <vector>
#include "config.h"

// posortowane po (ts, pid) – porządek Lamporta
struct QueueEntry {
    int ts, pid, cargo;
    bool operator<(const QueueEntry &o) const {
        return ts != o.ts ? ts < o.ts : pid < o.pid;
    }
};

using BusQueue = std::vector<QueueEntry>;

void queue_insert(BusQueue &q, int ts, int pid, int cargo);
void queue_remove(BusQueue &q, int pid);
void queue_remove_by_pid_ts(BusQueue &q, int pid, int ts);
int  queue_find_ts(const BusQueue &q, int pid);  // -1 jeśli brak
