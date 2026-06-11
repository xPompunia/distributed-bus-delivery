# Bus Simulation – Rozproszony algorytm Lamporta (C++17 + MPI)

## Opis problemu

Mieszkańcy wsi (Dubaice Świętokrzyskie) zamawiają towary z supermarketu przez busy.
Każdy bus ma pojemność `P`. Mieszkańcy wybierają bus i deklarują rozmiar cargo (`1..X`).
Bus rusza gdy jest pełny (nikt więcej się nie zmieści). Kierowca wyznaczany jest
deterministycznie na podstawie kolejności Lamporta – zostaje nim pasażer, który
„domknął" busa (albo pierwszy, który się nie zmieścił, jeśli bus nie wypełnił się idealnie).

## Struktura projektu

```
bus_cpp/
├── include/
│   ├── config.h      – stałe konfiguracyjne (constexpr)
│   ├── clock.h       – zegar Lamporta + makra LOG/VLOG  (inline, bez .cpp)
│   ├── messages.h    – struct Msg, MPI datatype, send/recv (inline, bez .cpp)
│   └── state.h       – enum class State, QueueEntry, ProcCtx, prototypy
└── src/
    ├── state.cpp     – cały algorytm: queue_*, check_bus, handle_*, do_drive, comm_loop
    └── main.cpp      – MPI init, rejestracja typu, wątki, pętla mieszkańca
```

## Parametry (include/config.h)

| Stała           | Domyślnie | Opis                         |
|-----------------|-----------|------------------------------|
| `NUM_BUSES`     | 2         | Liczba busów (B)             |
| `BUS_CAPACITY`  | 10        | Pojemność busa (P)           |
| `MAX_CARGO`     | 4         | Maks. cargo mieszkańca (X)   |
| `MIN_CARGO`     | 1         | Min. cargo mieszkańca        |
| `VERBOSE`       | true      | Szczegółowe logi (false=wyłącz) |

## Budowanie i uruchomienie

```bash
make              # kompilacja
make run          # mpirun -np 4 ./bus_sim
mpirun -np 8 ./bus_sim   # więcej procesów
make clean        # usuń pliki obiektowe i binarny
```

Wymagania: `mpicxx` (OpenMPI lub MPICH), kompilator z C++17, `libpthread`.

## Architektura wątków

Każdy proces MPI uruchamia dwa wątki:

- **Wątek główny** – logika mieszkańca: odpoczynek → `action_make_order()` → czekanie na `REST`.
- **Wątek komunikacyjny** – `comm_loop()`: blokuje się na `MPI_Recv` i obsługuje wszystkie
  przychodzące wiadomości, modyfikuje `ctx.state`.

Użyto `MPI_THREAD_FUNNELED` – MPI wywoływane wyłącznie z wątku komunikacyjnego
(po inicjalizacji w `main`). Synchronizacja między wątkami odbywa się przez `volatile`
odczyt `ctx.state` w wątku głównym + `usleep` spin-wait.

## Algorytm (skrót)

```
REST
 └─ action_make_order()  →  REQ broadcast  →  WAIT_ACK
      └─ n-1 ACK  →  check_bus()
           ├─ mieści się, load == P   →  DRIVING  →  REST
           ├─ mieści się, load < P    →  WAIT_BOARDING
           │    └─ START_DRIVING      →  DRIVING  →  REST
           └─ nie mieści się (pierwszy)  →  wyślij START_DRIVING  →  WAIT_QUEUE
                └─ RELEASE od pasażerów  →  check_bus()  →  ...
```

Pasażerowie po odebraniu `RETURN` wysyłają `RELEASE` i wracają do `REST`.
Procesy w `WAIT_QUEUE` wznawiają `check_bus` po każdym `RELEASE`.

## Typy wiadomości

| Tag               | Kierunek          | Opis                                              |
|-------------------|-------------------|---------------------------------------------------|
| `MSG_REQ`         | broadcast         | Żądanie miejsca w busie (ts, bus, cargo)          |
| `MSG_ACK`         | unicast (odpowiedź) | Potwierdzenie REQ                               |
| `MSG_START_DRIVING` | unicast         | Wyznaczenie kierowcy przez pierwszego który się nie zmieścił |
| `MSG_RETURN`      | broadcast         | Kierowca wrócił z towarem (lista pasażerów)       |
| `MSG_RELEASE`     | broadcast         | Usunięcie swojego REQ z kolejek innych procesów   |

## Złożoność

- **Komunikacyjna:** O(n) wiadomości na żądanie (REQ + n-1 ACK + ew. START_DRIVING + RETURN + RELEASE).
- **Czasowa:** O(1) rund logicznych (REQ → ACK to jedna runda).
