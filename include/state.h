#pragma once
#include <mutex>
#include "config.h"
#include "messages.h"
#include "queue.h"

extern std::mutex ctx_mutex;

// ── Process states ──
enum class State { REST, WAIT_ACK, WAIT_BOARDING, WAIT_QUEUE, WAIT_RETURN, DRIVING };

// ── Process context ──
struct ProcCtx {
    State state    = State::REST;
    int   n_procs  = 0;

    int my_bus     = -1;
    int my_cargo   = 0;
    int my_req_ts  = 0;
    int ack_count  = 0;

    // START_DRIVING may arrive before all ACKs -> once ACKs are collected, drive immediately
    bool designated_driver = false;

    BusQueue queues[NUM_BUSES];
};

extern ProcCtx ctx;

void state_init(int n_procs);
void action_make_order(int bus, int cargo);
void check_bus(int b);
void do_drive(int bus);
void comm_loop();

void handle_req(int sender, const Msg &m);
void handle_ack(const Msg &m);
void handle_start_driving(const Msg &m);
void handle_return(const Msg &m);
void handle_release(int sender, const Msg &m);
