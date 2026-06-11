#include <mpi.h>
#include <pthread.h>
#include <cstdlib>
#include <cstdio>
#include <unistd.h>
#include <ctime>

#include "config.h"
#include "clock.h"
#include "messages.h"
#include "state.h"

// ── Communication thread ──
static void *comm_thread_fn(void *) {
    comm_loop();
    return nullptr;
}

static State state_snapshot() {
    std::lock_guard<std::mutex> lk(ctx_mutex);
    return ctx.state;
}

// ── Resident loop (main thread) ──
//
// Loop:
//  REST → rest → place an order → WAIT_ACK
//  → (via comm thread) WAIT_BOARDING / WAIT_QUEUE / DRIVING
//  → back to REST
static void resident_loop() {
    while (true) {
        State s = state_snapshot();

        if (s == State::REST) {
            int ms = REST_TIME_MIN + rand() % (REST_TIME_MAX - REST_TIME_MIN + 1);
            LOG("Resting for %d ms", ms);
            usleep(ms * 1000);

            int bus   = rand() % NUM_BUSES;
            int cargo = MIN_CARGO + rand() % (MAX_CARGO - MIN_CARGO + 1);

            LOG("Requesting a seat: bus=%d cargo=%d", bus, cargo);
            action_make_order(bus, cargo);
        } else {
            // WAIT_ACK / WAIT_BOARDING / WAIT_QUEUE / DRIVING - wait for the comm thread
            usleep(50'000);
        }
    }
}

int main(int argc, char **argv) {
    int provided;
    MPI_Init_thread(&argc, &argv, MPI_THREAD_MULTIPLE, &provided);
    if (provided < MPI_THREAD_MULTIPLE) {
        std::fprintf(stderr, "MPI does not support MPI_THREAD_MULTIPLE!\n");
        MPI_Abort(MPI_COMM_WORLD, 1);
    }

    int n_procs;
    MPI_Comm_size(MPI_COMM_WORLD, &n_procs);
    MPI_Comm_rank(MPI_COMM_WORLD, &my_pid);

    std::srand(static_cast<unsigned>(std::time(nullptr)) ^ (my_pid * 1'234'567u));

    register_msg_type();
    state_init(n_procs);

    pthread_t comm_thread;
    pthread_create(&comm_thread, nullptr, comm_thread_fn, nullptr);

    resident_loop();

    pthread_join(comm_thread, nullptr);
    MPI_Type_free(&MPI_MSG_TYPE);
    MPI_Finalize();
    return 0;
}
