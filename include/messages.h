#pragma once
#include <mpi.h>
#include "config.h"
#include "clock.h"
#include "log.h"

constexpr int MAX_PROCS = 64;

// A single MPI message structure carries all needed data.
// passengers[] + passenger_ts[]: passenger list of a cycle (RETURN, RELEASE from the driver)
// target_ts: queue-entry ts of the designated driver (START_DRIVING)
struct Msg {
    int ts                       = 0;
    int bus                      = 0;
    int cargo                    = 0;
    int target_ts                = 0;
    int num_passengers           = 0;
    int passengers[MAX_PROCS]    = {};
    int passenger_ts[MAX_PROCS]  = {};
};

inline MPI_Datatype MPI_MSG_TYPE;

inline void register_msg_type() {
    Msg dummy;
    int          lengths[7]  = {1, 1, 1, 1, 1, MAX_PROCS, MAX_PROCS};
    MPI_Aint     offsets[7];
    MPI_Datatype types[7]    = {MPI_INT, MPI_INT, MPI_INT, MPI_INT, MPI_INT, MPI_INT, MPI_INT};

    MPI_Get_address(&dummy.ts,              &offsets[0]);
    MPI_Get_address(&dummy.bus,             &offsets[1]);
    MPI_Get_address(&dummy.cargo,           &offsets[2]);
    MPI_Get_address(&dummy.target_ts,       &offsets[3]);
    MPI_Get_address(&dummy.num_passengers,  &offsets[4]);
    MPI_Get_address(&dummy.passengers[0],   &offsets[5]);
    MPI_Get_address(&dummy.passenger_ts[0], &offsets[6]);

    MPI_Aint base = offsets[0];
    for (auto &o : offsets) o -= base;

    MPI_Type_create_struct(7, lengths, offsets, types, &MPI_MSG_TYPE);
    MPI_Type_commit(&MPI_MSG_TYPE);
}

inline void msg_send(int dest, int tag, Msg &msg) {
    msg.ts = clock_tick();
    MPI_Send(&msg, 1, MPI_MSG_TYPE, dest, tag, MPI_COMM_WORLD);
    VLOG("-> tag=%d to pid=%d ts=%d bus=%d", tag, dest, msg.ts, msg.bus);
}

inline void msg_broadcast(int tag, Msg &msg, int n_procs) {
    msg.ts = clock_tick();
    for (int i = 0; i < n_procs; i++)
        if (i != my_pid)
            MPI_Send(&msg, 1, MPI_MSG_TYPE, i, tag, MPI_COMM_WORLD);
    VLOG("-> broadcast tag=%d ts=%d bus=%d", tag, msg.ts, msg.bus);
}

inline int msg_recv(Msg &out, int &sender) {
    MPI_Status status;
    MPI_Recv(&out, 1, MPI_MSG_TYPE, MPI_ANY_SOURCE, MPI_ANY_TAG,
             MPI_COMM_WORLD, &status);
    sender = status.MPI_SOURCE;
    return status.MPI_TAG;
}
