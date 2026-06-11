# distributed-bus-delivery

A distributed bus-delivery simulation in C++17 + MPI, built on Lamport logical
clocks. Village residents order goods from a supermarket via shared buses;
processes agree on seat allocation and driver election without any central
coordinator.

## Problem

Residents order goods delivered by buses, each with capacity `P`. A resident
picks a bus and declares a cargo size (`1..X`). A bus departs once it is full
(nobody else fits). The driver is chosen deterministically from the Lamport
ordering: the passenger who "closed" the bus (or, if the bus did not fill up
exactly, the first one who did not fit designates the last passenger that did).

## Project structure

```
include/
  config.h      - simulation constants (constexpr)
  clock.h       - Lamport clock (inline, header-only)
  log.h         - LOG/VLOG macros with per-process colors
  messages.h    - Msg struct, MPI datatype, send/recv helpers (header-only)
  queue.h       - QueueEntry sorted by (ts, pid), BusQueue prototypes
  state.h       - State enum, ProcCtx, handler prototypes
src/
  main.cpp      - MPI init, datatype registration, threads, resident loop
  queue.cpp     - request-queue operations
  state.cpp     - the algorithm: check_bus, do_drive, message handlers, comm_loop
```

## Parameters (include/config.h)

| Constant       | Default | Description                     |
|----------------|---------|---------------------------------|
| `NUM_BUSES`    | 2       | Number of buses (B)             |
| `BUS_CAPACITY` | 5       | Bus capacity (P)                |
| `MAX_CARGO`    | 5       | Max cargo per resident (X)      |
| `MIN_CARGO`    | 3       | Min cargo per resident          |
| `VERBOSE`      | true    | Detailed logs (false = off)     |

## Building and running

```bash
make                     # compile
make run                 # mpirun -np 4 ./bus_sim
mpirun -np 8 ./bus_sim   # more processes
make clean               # remove objects and the binary
```

Requirements: `mpicxx` (OpenMPI or MPICH), a C++17 compiler, `libpthread`.

## Thread architecture

Each MPI process runs two threads:

- **Main thread** – resident logic: rest → `action_make_order()` → wait for `REST`.
- **Communication thread** – `comm_loop()`: blocks on `MPI_Recv` and handles all
  incoming messages, modifying `ctx.state`.

MPI is initialized with `MPI_THREAD_MULTIPLE`; shared state is guarded by
`ctx_mutex`, and the main thread polls a locked snapshot of `ctx.state`.

## Algorithm (overview)

```
REST
 └─ action_make_order()  →  REQ broadcast  →  WAIT_ACK
      └─ n-1 ACK  →  check_bus()
           ├─ I fit, load == P   →  DRIVING  →  REST
           ├─ I fit, load < P    →  WAIT_BOARDING
           │    └─ START_DRIVING →  DRIVING  →  REST
           └─ I don't fit (first overflow)  →  send START_DRIVING  →  WAIT_QUEUE
                └─ RELEASE from passengers  →  check_bus()  →  ...
```

Passengers send `RELEASE` after receiving `RETURN` and go back to `REST`.
Processes in `WAIT_QUEUE` re-run `check_bus` after every `RELEASE`.

## Message types

| Tag                 | Direction         | Description                                          |
|---------------------|-------------------|------------------------------------------------------|
| `MSG_REQ`           | broadcast         | Request for a seat on a bus (ts, bus, cargo)         |
| `MSG_ACK`           | unicast (reply)   | Acknowledgement of a REQ                             |
| `MSG_START_DRIVING` | unicast           | Driver designation by the first process that overflowed |
| `MSG_RETURN`        | broadcast         | Driver returned with the goods (passenger list)      |
| `MSG_RELEASE`       | broadcast         | Removes the sender's REQ from other processes' queues |

## Complexity

- **Messages:** O(n) per request (REQ + n-1 ACK + possibly START_DRIVING + RETURN + RELEASE).
- **Time:** O(1) logical rounds (REQ → ACK is a single round).
