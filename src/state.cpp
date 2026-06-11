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
// Akcja: złożenie zamówienia (wywoływane z REST przez wątek główny)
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

    LOG("Zlozylem zamowienie: bus=%d cargo=%d ts=%d", bus, cargo, ctx.my_req_ts);
}

// ─────────────────────────────────────────────
// SprawdzBus(b) – kluczowa procedura z opisu algorytmu
//
// Iteruje posortowaną WaitQueue[b] dodając cargo do load, dopóki load+cargo ≤ P.
// Zatrzymuje się PO swoim pid. Bus jest PEŁNY jeśli load == P lub kolejne żądanie
// by przekroczyło P. Kierowca = ostatni dodany pasażer (lub jeśli ja się nie
// mieszczę, wysyłam START_DRIVING do ostatniego pasażera).
// ─────────────────────────────────────────────
void sprawdz_bus(int b) {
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
            // wchodzi do busa
            load += e.cargo;
            result.passengers[result.num_passengers]    = e.pid;
            result.passenger_ts[result.num_passengers]  = e.ts;
            result.num_passengers++;
            last_passenger    = e.pid;
            last_passenger_ts = e.ts;

            // Bus pełny gdy load == P lub następne żądanie by przekroczyło P
            if (load == BUS_CAPACITY) {
                bus_full = true;
            } else if (i + 1 < q.size() &&
                       load + q[i + 1].cargo > BUS_CAPACITY) {
                bus_full = true;
            }

            if (e.pid == my_pid) {
                my_in_passengers = true;
                break;   // Az dotrę do swojego pid (i stop po swoim pidzie)
            }
        } else {
            // nie mieści się
            bus_full = true;
            if (e.pid == my_pid) {
                i_overflowed = true;
            }
            break;
        }
    }

    if (my_in_passengers) {
        if (bus_full && last_passenger == my_pid) {
            // Jestem ostatnim pasażerem zamykającego się cyklu → zostaję kierowcą
            LOG("Bus %d pelny (load=%d/%d) – zostaję kierowcą", b, load, BUS_CAPACITY);
            do_drive(b);
        } else if (ctx.designated_driver) {
            // START_DRIVING dotarło wcześniej (w WAIT_ACK), teraz po SprawdzBus jadę
            LOG("Mialem pending START_DRIVING – jadę bus=%d", b);
            do_drive(b);
        } else if (bus_full) {
            // Jestem pasażerem zamykającego się cyklu, czekam na powrót.
            // Kierowca = last_passenger. Wysyłam mu START_DRIVING, by każdy obserwator
            // mógł go „obudzić" niezależnie (lokalne kolejki mogą się różnić, więc
            // dublujemy sygnał – odbiorca i tak filtruje po target_ts).
            if (last_passenger != my_pid && last_passenger >= 0) {
                Msg sd = result;
                sd.target_ts = last_passenger_ts;
                msg_send(last_passenger, MSG_START_DRIVING, sd);
                VLOG("Wysylam START_DRIVING do pid=%d (target_ts=%d) bus=%d (load=%d)",
                     last_passenger, last_passenger_ts, b, load);
            }
            if (ctx.state != State::WAIT_RETURN) {
                ctx.state = State::WAIT_RETURN;
                LOG("Mieszcze sie w busie %d (load=%d/%d) – czekam na powrot",
                    b, load, BUS_CAPACITY);
            }
        } else {
            // Bus nie pełny – czekam na kolejnych pasażerów
            if (ctx.state != State::WAIT_BOARDING) {
                ctx.state = State::WAIT_BOARDING;
                LOG("Mieszcze sie w busie %d (load=%d/%d) – czekam na odjazd",
                    b, load, BUS_CAPACITY);
            }
        }
    } else if (i_overflowed) {
        // Nie zmieściłem się – wysyłam START_DRIVING do ostatniego pasażera
        if (last_passenger >= 0) {
            Msg sd = result;
            sd.target_ts = last_passenger_ts;
            msg_send(last_passenger, MSG_START_DRIVING, sd);
            LOG("Wysylam START_DRIVING do pid=%d (target_ts=%d) bus=%d (load=%d/%d)",
                last_passenger, last_passenger_ts, b, load, BUS_CAPACITY);
        }
        if (ctx.state != State::WAIT_QUEUE) {
            ctx.state = State::WAIT_QUEUE;
            LOG("Nie mieszcze sie w busie %d – czekam w kolejce", b);
        }
    } else {
        // Ktoś przede mną zapełnił/przekroczył busa
        if (ctx.state != State::WAIT_QUEUE) {
            ctx.state = State::WAIT_QUEUE;
            LOG("Ktos przede mna zapenil bus %d – czekam w kolejce", b);
        }
    }
}

// ─────────────────────────────────────────────
// DRIVING – kurs i powrót
// Wywoływane pod ctx_mutex. Ustawia stan REST przed powrotem.
// ─────────────────────────────────────────────
void do_drive(int bus) {
    ctx.state = State::DRIVING;

    // Lokalna lista pasażerów (kierowca buduje ją na podstawie WŁASNEJ kolejki)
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

    LOG("==> JESTEM KIEROWCA busa %d z %d pasazerami (load=%d) – odjezdzam!",
        bus, trip.num_passengers, load);

    int ms = DRIVE_TIME_MIN + rand() % (DRIVE_TIME_MAX - DRIVE_TIME_MIN + 1);

    // jazda trwa kilka sekund – nie blokujemy comm_thread
    ctx_mutex.unlock();
    usleep(ms * 1000);
    ctx_mutex.lock();

    // RETURN niesie listę pasażerów (z ts) – każdy się sam pozna i wyśle RELEASE
    msg_broadcast(MSG_RETURN, trip, ctx.n_procs);

    // RELEASE od kierowcy: niesie też listę (pid,ts) – odbiorcy usuwają je
    // atomowo, ale TYLKO gdy ts pasuje (passenger_ts), więc nie zniszczymy
    // świeżych wpisów pasażerów po REST.
    Msg rel = trip;
    msg_broadcast(MSG_RELEASE, rel, ctx.n_procs);

    // Lokalnie usuwam siebie + wszystkich pasażerów
    for (int i = 0; i < trip.num_passengers; i++)
        queue_remove_by_pid_ts(ctx.queues[bus], trip.passengers[i], trip.passenger_ts[i]);

    LOG("<== Wrocilem z kursu busa %d", bus);
    ctx.state = State::REST;
    ctx.my_bus = -1;
    ctx.designated_driver = false;
}

// ─────────────────────────────────────────────
// Handlery wiadomości (wywoływane z comm_loop pod ctx_mutex)
// ─────────────────────────────────────────────
void handle_req(int sender, const Msg &m) {
    queue_insert(ctx.queues[m.bus], m.ts, sender, m.cargo);

    Msg ack;
    ack.bus = m.bus;
    msg_send(sender, MSG_ACK, ack);

    // Spec: WAIT_BOARDING + REQ → SprawdzBus.
    // (W WAIT_QUEUE nie wywołujemy – nowy REQ trafia na koniec kolejki,
    //  nie zmienia naszej pozycji.)
    if (ctx.state == State::WAIT_BOARDING && m.bus == ctx.my_bus)
        sprawdz_bus(ctx.my_bus);
}

void handle_ack(const Msg &m) {
    if (ctx.state != State::WAIT_ACK) return;
    if (m.bus != ctx.my_bus)         return;

    if (++ctx.ack_count < ctx.n_procs - 1) return;

    LOG("Zebrano wszystkie ACK dla bus=%d", ctx.my_bus);

    if (ctx.designated_driver) {
        // START_DRIVING dotarło wcześniej – jedziemy od razu
        do_drive(ctx.my_bus);
    } else {
        // Standardowe wejście do oceny stanu
        ctx.state = State::WAIT_BOARDING;
        sprawdz_bus(ctx.my_bus);
    }
}

void handle_start_driving(const Msg &m) {
    // Sprawdzamy czy START_DRIVING jest aktualne: mój wpis w kolejce musi mieć
    // ts == m.target_ts. W przeciwnym razie to spóźniony sygnał z poprzedniego
    // cyklu (gdy zdążyłem już dostać towar i złożyć nowe zamówienie).
    int my_ts = queue_find_ts(ctx.queues[m.bus], my_pid);
    if (my_ts == -1 || my_ts != m.target_ts) {
        VLOG("START_DRIVING zignorowany – bus=%d target_ts=%d my_ts=%d state=%d",
             m.bus, m.target_ts, my_ts, static_cast<int>(ctx.state));
        return;
    }
    if (m.bus != ctx.my_bus) return;

    switch (ctx.state) {
        case State::WAIT_ACK:
            // Jeszcze nie zebrałem ACK – zapamiętuję
            ctx.designated_driver = true;
            VLOG("START_DRIVING przyszlo w WAIT_ACK – zapamietuje");
            break;
        case State::WAIT_BOARDING:
        case State::WAIT_QUEUE:
        case State::WAIT_RETURN:
            LOG("Otrzymano START_DRIVING bus=%d – zostaję kierowcą", m.bus);
            do_drive(m.bus);
            break;
        default:
            VLOG("START_DRIVING zignorowany – nieprawidlowy stan=%d",
                 static_cast<int>(ctx.state));
            break;
    }
}

void handle_return(const Msg &m) {
    // Czy jestem na liście pasażerów tego kursu?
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

    LOG("Odebralem towary z busa %d – wysylam RELEASE i wracam do REST", m.bus);

    Msg rel;
    rel.bus = m.bus;
    msg_broadcast(MSG_RELEASE, rel, ctx.n_procs);

    queue_remove(ctx.queues[m.bus], my_pid);
    ctx.state = State::REST;
    ctx.my_bus = -1;
    ctx.designated_driver = false;
}

void handle_release(int sender, const Msg &m) {
    // RELEASE od pasażera (handle_return): num_passengers==0 → usuwamy tylko nadawcę.
    // RELEASE od kierowcy (do_drive): niesie listę pasażerów + passenger_ts –
    // usuwamy ich wpisy TYLKO gdy ts się zgadza (chroni świeże wpisy po REST).
    queue_remove(ctx.queues[m.bus], sender);
    for (int i = 0; i < m.num_passengers; i++) {
        if (m.passengers[i] == sender) continue;
        queue_remove_by_pid_ts(ctx.queues[m.bus],
                               m.passengers[i], m.passenger_ts[i]);
    }
    VLOG("RELEASE od pid=%d bus=%d (z %d pasazerow)",
         sender, m.bus, m.num_passengers);

    if (m.bus == ctx.my_bus &&
        (ctx.state == State::WAIT_BOARDING || ctx.state == State::WAIT_QUEUE))
        sprawdz_bus(ctx.my_bus);
}

// ─────────────────────────────────────────────
// Pętla komunikacyjna (osobny wątek)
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
            default: VLOG("Nieznany tag=%d od pid=%d", tag, sender);
        }
    }
}
