#include "queue.h"
#include <algorithm>

void queue_insert(BusQueue &q, int ts, int pid, int cargo) {
    // Nowy REQ od tego pid – usuwamy ewentualny stary wpis (z poprzedniego
    // cyklu, którego RELEASE jeszcze nie dotarł). Bez tego stary wpis blokowałby
    // nowy i kolejki różnych procesów rozjeżdżałyby się.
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
