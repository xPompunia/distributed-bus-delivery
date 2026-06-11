#include "queue.h"
#include <algorithm>

void queue_insert(BusQueue &q, int ts, int pid, int cargo) {
    // New REQ from this pid - remove any stale entry (from a previous cycle
    // whose RELEASE has not arrived yet). Without this, the old entry would
    // block the new one and the queues of different processes would diverge.
    queue_remove(q, pid);
    QueueEntry e{ts, pid, cargo};
    q.insert(std::lower_bound(q.begin(), q.end(), e), e);
}

void queue_remove(BusQueue &q, int pid) {
    q.erase(std::remove_if(q.begin(), q.end(),
        [pid](const QueueEntry &e){ return e.pid == pid; }), q.end());
}

void queue_remove_by_pid_ts(BusQueue &q, int pid, int ts) {
    q.erase(std::remove_if(q.begin(), q.end(),
        [pid, ts](const QueueEntry &e){ return e.pid == pid && e.ts == ts; }),
        q.end());
}

int queue_find_ts(const BusQueue &q, int pid) {
    for (const auto &e : q) if (e.pid == pid) return e.ts;
    return -1;
}
