#include "state.h"
#include "clock.h"
#include "log.h"
#include <unistd.h>
#include <cstdlib>
#include <algorithm>

ProcCtx    ctx;
std::mutex ctx_mutex;

void state_init(int n_procs) {
    ctx.n_procs = n_procs;
    ctx.state   = State::REST;
}

// ─────────────────────────────────────────────
// Action: place an order (called from REST by the main thread)
// ─────────────────────────────────────────────
void action_make_order(int bus, int cargo) {
    std::lock_guard<std::mutex> lk(ctx_mutex);

    ctx.my_bus            = bus;
    ctx.my_cargo          = cargo;
    ctx.ack_count         = 0;
    ctx.designated_driver = false;

    Msg m;
    m.bus   = bus;
    m.cargo = cargo;

    ctx.state = State::WAIT_ACK;
    msg_broadcast(MSG_REQ, m, ctx.n_procs);

    ctx.my_req_ts = m.ts;
    queue_insert(ctx.queues[bus], m.ts, my_pid, cargo);

    LOG("Placed order: bus=%d cargo=%d ts=%d", bus, cargo, ctx.my_req_ts);
}

// ─────────────────────────────────────────────
// check_bus(b) – the core procedure of the algorithm
//
// Iterates the sorted WaitQueue[b], adding cargo to load while load+cargo <= P.
// Stops AFTER reaching our own pid. The bus is FULL when load == P or the next
// request would exceed P. The driver is the last passenger added (or, if we do
// not fit, we send START_DRIVING to the last passenger).
// ─────────────────────────────────────────────
void check_bus(int b) {
    if (b != ctx.my_bus) return;
    if (ctx.state != State::WAIT_BOARDING && ctx.state != State::WAIT_QUEUE)
        return;

    auto &q = ctx.queues[b];

    int load = 0;
    int last_passenger    = -1;
    int last_passenger_ts = -1;
    bool my_in_passengers = false;
    bool bus_full         = false;
    bool i_overflowed     = false;

    Msg result;
    result.bus = b;
    result.num_passengers = 0;

    for (size_t i = 0; i < q.size(); ++i) {
        const auto &e = q[i];

        if (load + e.cargo <= BUS_CAPACITY) {
            // fits in the bus
            load += e.cargo;
            result.passengers[result.num_passengers]    = e.pid;
            result.passenger_ts[result.num_passengers]  = e.ts;
            result.num_passengers++;
            last_passenger    = e.pid;
            last_passenger_ts = e.ts;

            // Bus is full when load == P or the next request would exceed P
            if (load == BUS_CAPACITY) {
                bus_full = true;
            } else if (i + 1 < q.size() &&
                       load + q[i + 1].cargo > BUS_CAPACITY) {
                bus_full = true;
            }

            if (e.pid == my_pid) {
                my_in_passengers = true;
                break;   // iterate until our own pid (and stop right after it)
            }
        } else {
            // does not fit
            bus_full = true;
            if (e.pid == my_pid) {
                i_overflowed = true;
            }
            break;
        }
    }

    if (my_in_passengers) {
        if (bus_full && last_passenger == my_pid) {
            // I am the last passenger of a closing cycle -> I become the driver
            LOG("Bus %d full (load=%d/%d) - becoming the driver", b, load, BUS_CAPACITY);
            do_drive(b);
        } else if (ctx.designated_driver) {
            // START_DRIVING arrived earlier (in WAIT_ACK); after check_bus we drive
            LOG("Had a pending START_DRIVING - driving bus=%d", b);
            do_drive(b);
        } else if (bus_full) {
            // I am a passenger of a closing cycle, waiting for the return.
            // Driver = last_passenger. We send START_DRIVING so every observer
            // can wake the driver independently (local queues may differ, so the
            // signal is duplicated - the receiver filters by target_ts anyway).
            if (last_passenger != my_pid && last_passenger >= 0) {
                Msg sd = result;
                sd.target_ts = last_passenger_ts;
                msg_send(last_passenger, MSG_START_DRIVING, sd);
                VLOG("Sending START_DRIVING to pid=%d (target_ts=%d) bus=%d (load=%d)",
                     last_passenger, last_passenger_ts, b, load);
            }
            if (ctx.state != State::WAIT_RETURN) {
                ctx.state = State::WAIT_RETURN;
                LOG("I fit in bus %d (load=%d/%d) - waiting for the return",
                    b, load, BUS_CAPACITY);
            }
        } else {
            // Bus not full yet - waiting for more passengers
            if (ctx.state != State::WAIT_BOARDING) {
                ctx.state = State::WAIT_BOARDING;
                LOG("I fit in bus %d (load=%d/%d) - waiting for departure",
                    b, load, BUS_CAPACITY);
            }
        }
    } else if (i_overflowed) {
        // I did not fit - sending START_DRIVING to the last passenger
        if (last_passenger >= 0) {
            Msg sd = result;
            sd.target_ts = last_passenger_ts;
            msg_send(last_passenger, MSG_START_DRIVING, sd);
            LOG("Sending START_DRIVING to pid=%d (target_ts=%d) bus=%d (load=%d/%d)",
                last_passenger, last_passenger_ts, b, load, BUS_CAPACITY);
        }
        if (ctx.state != State::WAIT_QUEUE) {
            ctx.state = State::WAIT_QUEUE;
            LOG("I do not fit in bus %d - waiting in the queue", b);
        }
    } else {
        // Someone ahead of me filled/overflowed the bus
        if (ctx.state != State::WAIT_QUEUE) {
            ctx.state = State::WAIT_QUEUE;
            LOG("Someone ahead of me filled bus %d - waiting in the queue", b);
        }
    }
}

// ─────────────────────────────────────────────
// DRIVING – the trip and the return
// Called under ctx_mutex. Sets the state back to REST before returning.
// ─────────────────────────────────────────────
void do_drive(int bus) {
    ctx.state = State::DRIVING;

    // Local passenger list (the driver builds it from its OWN queue)
    Msg trip;
    trip.bus = bus;
    trip.num_passengers = 0;

    int load = 0;
    auto &q = ctx.queues[bus];
    for (const auto &e : q) {
        if (load + e.cargo > BUS_CAPACITY) break;
        load += e.cargo;
        trip.passengers[trip.num_passengers]    = e.pid;
        trip.passenger_ts[trip.num_passengers]  = e.ts;
        trip.num_passengers++;
        if (e.pid == my_pid) break;
    }

    LOG("==> I AM THE DRIVER of bus %d with %d passengers (load=%d) - departing!",
        bus, trip.num_passengers, load);

    int ms = DRIVE_TIME_MIN + rand() % (DRIVE_TIME_MAX - DRIVE_TIME_MIN + 1);

    // the trip takes a few seconds - do not block the comm thread
    ctx_mutex.unlock();
    usleep(ms * 1000);
    ctx_mutex.lock();

    // RETURN carries the passenger list (with ts) - everyone recognizes
    // themselves and sends RELEASE
    msg_broadcast(MSG_RETURN, trip, ctx.n_procs);

    // RELEASE from the driver: also carries the (pid, ts) list - receivers
    // remove the entries atomically, but ONLY when the ts matches
    // (passenger_ts), so fresh entries made after REST are not destroyed.
    Msg rel = trip;
    msg_broadcast(MSG_RELEASE, rel, ctx.n_procs);

    // Locally remove myself + all passengers
    for (int i = 0; i < trip.num_passengers; i++)
        queue_remove_by_pid_ts(ctx.queues[bus], trip.passengers[i], trip.passenger_ts[i]);

    LOG("<== Returned from the trip of bus %d", bus);
    ctx.state = State::REST;
    ctx.my_bus = -1;
    ctx.designated_driver = false;
}

// ─────────────────────────────────────────────
// Message handlers (called from comm_loop under ctx_mutex)
// ─────────────────────────────────────────────
void handle_req(int sender, const Msg &m) {
    queue_insert(ctx.queues[m.bus], m.ts, sender, m.cargo);

    Msg ack;
    ack.bus = m.bus;
    msg_send(sender, MSG_ACK, ack);

    // Spec: WAIT_BOARDING + REQ -> check_bus.
    // (Not called in WAIT_QUEUE - a new REQ lands at the end of the queue
    //  and does not change our position.)
    if (ctx.state == State::WAIT_BOARDING && m.bus == ctx.my_bus)
        check_bus(ctx.my_bus);
}

void handle_ack(const Msg &m) {
    if (ctx.state != State::WAIT_ACK) return;
    if (m.bus != ctx.my_bus)         return;

    if (++ctx.ack_count < ctx.n_procs - 1) return;

    LOG("Collected all ACKs for bus=%d", ctx.my_bus);

    if (ctx.designated_driver) {
        // START_DRIVING arrived earlier - drive immediately
        do_drive(ctx.my_bus);
    } else {
        // Standard entry into state evaluation
        ctx.state = State::WAIT_BOARDING;
        check_bus(ctx.my_bus);
    }
}

void handle_start_driving(const Msg &m) {
    // Check whether the START_DRIVING is current: our queue entry must have
    // ts == m.target_ts. Otherwise it is a late signal from a previous cycle
    // (we already received our goods and placed a new order).
    int my_ts = queue_find_ts(ctx.queues[m.bus], my_pid);
    if (my_ts == -1 || my_ts != m.target_ts) {
        VLOG("START_DRIVING ignored - bus=%d target_ts=%d my_ts=%d state=%d",
             m.bus, m.target_ts, my_ts, static_cast<int>(ctx.state));
        return;
    }
    if (m.bus != ctx.my_bus) return;

    switch (ctx.state) {
        case State::WAIT_ACK:
            // ACKs not collected yet - remember for later
            ctx.designated_driver = true;
            VLOG("START_DRIVING arrived in WAIT_ACK - remembering");
            break;
        case State::WAIT_BOARDING:
        case State::WAIT_QUEUE:
        case State::WAIT_RETURN:
            LOG("Received START_DRIVING bus=%d - becoming the driver", m.bus);
            do_drive(m.bus);
            break;
        default:
            VLOG("START_DRIVING ignored - invalid state=%d",
                 static_cast<int>(ctx.state));
            break;
    }
}

void handle_return(const Msg &m) {
    // Am I on the passenger list of this trip?
    bool me_in = false;
    for (int i = 0; i < m.num_passengers; i++)
        if (m.passengers[i] == my_pid) { me_in = true; break; }

    if (!me_in) return;
    if (m.bus != ctx.my_bus) return;
    if (ctx.state != State::WAIT_ACK &&
        ctx.state != State::WAIT_BOARDING &&
        ctx.state != State::WAIT_QUEUE &&
        ctx.state != State::WAIT_RETURN)
        return;

    LOG("Received my goods from bus %d - sending RELEASE and returning to REST", m.bus);

    Msg rel;
    rel.bus = m.bus;
    msg_broadcast(MSG_RELEASE, rel, ctx.n_procs);

    queue_remove(ctx.queues[m.bus], my_pid);
    ctx.state = State::REST;
    ctx.my_bus = -1;
    ctx.designated_driver = false;
}

void handle_release(int sender, const Msg &m) {
    // RELEASE from a passenger (handle_return): num_passengers==0 -> remove only the sender.
    // RELEASE from the driver (do_drive): carries the passenger list + passenger_ts -
    // their entries are removed ONLY when the ts matches (protects fresh entries after REST).
    queue_remove(ctx.queues[m.bus], sender);
    for (int i = 0; i < m.num_passengers; i++) {
        if (m.passengers[i] == sender) continue;
        queue_remove_by_pid_ts(ctx.queues[m.bus],
                               m.passengers[i], m.passenger_ts[i]);
    }
    VLOG("RELEASE from pid=%d bus=%d (with %d passengers)",
         sender, m.bus, m.num_passengers);

    if (m.bus == ctx.my_bus &&
        (ctx.state == State::WAIT_BOARDING || ctx.state == State::WAIT_QUEUE))
        check_bus(ctx.my_bus);
}

// ─────────────────────────────────────────────
// Communication loop (separate thread)
// ─────────────────────────────────────────────
void comm_loop() {
    while (true) {
        Msg m;
        int sender;
        int tag = msg_recv(m, sender);

        std::lock_guard<std::mutex> lk(ctx_mutex);
        clock_update(m.ts);

        switch (tag) {
            case MSG_REQ:           handle_req(sender, m);          break;
            case MSG_ACK:           handle_ack(m);                  break;
            case MSG_START_DRIVING: handle_start_driving(m);        break;
            case MSG_RETURN:        handle_return(m);               break;
            case MSG_RELEASE:       handle_release(sender, m);      break;
            default: VLOG("Unknown tag=%d from pid=%d", tag, sender);
        }
    }
}
