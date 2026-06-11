#pragma once

// ── Parametry symulacji ──
constexpr int NUM_BUSES      = 2;
constexpr int BUS_CAPACITY   = 5;
constexpr int MAX_CARGO      = 5;
constexpr int MIN_CARGO      = 3;

// ── Zakresy czasów (ms) ──
constexpr int REST_TIME_MIN  = 500;
constexpr int REST_TIME_MAX  = 2000;
constexpr int DRIVE_TIME_MIN = 1000;
constexpr int DRIVE_TIME_MAX = 3000;

// ── Tagi wiadomości MPI ──
constexpr int MSG_REQ           = 10;
constexpr int MSG_ACK           = 11;
constexpr int MSG_START_DRIVING = 12;
constexpr int MSG_RETURN        = 13;
constexpr int MSG_RELEASE       = 14;

// ── Szczegółowe logi (0 = wyłączone) ──
constexpr bool VERBOSE = true;
