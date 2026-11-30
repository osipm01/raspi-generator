#pragma once

#include <string_view>
#include <array>

// ==========================================================
// Базовые размеры
// ==========================================================
inline constexpr int DAYS = 5;
inline constexpr int SLOTS_PER_DAY = 6;
inline constexpr int TOTAL_SLOTS = DAYS * SLOTS_PER_DAY;  // 30

inline constexpr std::array<std::string_view, DAYS> DAY_NAMES = {
    "Пн", "Вт", "Ср", "Чт", "Пт"
};

// ==========================================================
// Чётность недели
// ==========================================================
enum class Parity : int {
    Both = 0,
    Odd  = 1,
    Even = 2
};

// Аналог PARITY_WEEKS. Возвращаем массив и его реальный размер.
struct ParityWeeksInfo {
    std::array<int, 2> weeks;
    int size;
};

inline constexpr ParityWeeksInfo get_parity_weeks(Parity p) {
    switch (p) {
        case Parity::Both: return { {0, 1}, 2 };
        case Parity::Odd:  return { {0},    1 };
        case Parity::Even: return { {1},    1 };
        default:           return { {},     0 };
    }
}

inline constexpr std::string_view get_parity_label(Parity p) {
    switch (p) {
        case Parity::Both: return "Каждая";
        case Parity::Odd:  return "Нечётная";
        case Parity::Even: return "Чётная";
        default:           return "";
    }
}

inline constexpr std::string_view get_parity_short(Parity p) {
    switch (p) {
        case Parity::Both: return "";
        case Parity::Odd:  return "[нечёт] ";
        case Parity::Even: return "[чёт] ";
        default:           return "";
    }
}

// ==========================================================
// Тип занятия
// ==========================================================
enum class ClassKind {
    Lecture,
    Practice,
    Lab
};

inline constexpr std::string_view get_kind_label(ClassKind k) {
    switch (k) {
        case ClassKind::Lecture:  return "Лекция";
        case ClassKind::Practice: return "Практика";
        case ClassKind::Lab:      return "Лабораторная";
        default:                  return "";
    }
}

inline constexpr std::string_view get_kind_short(ClassKind k) {
    switch (k) {
        case ClassKind::Lecture:  return "лек.";
        case ClassKind::Practice: return "пр.";
        case ClassKind::Lab:      return "лаб.";
        default:                  return "";
    }
}

// ==========================================================
// Ансамбли корпусов
// ==========================================================
inline constexpr int get_synth_ensemble(int building_id) {
    switch (building_id) {
        case 0: return 0;
        case 1: return 0;
        case 2: return 2;
        case 3: return 3;
        case 4: return 3;
        default: return -1; // Если ID корпуса не из тестовых данных
    }
}

// ==========================================================
// Веса штрафов
// ==========================================================
inline constexpr int W_CONFLICT_TEACHER      = 1000;
inline constexpr int W_CONFLICT_GROUP        = 1000;
inline constexpr int W_CONFLICT_ROOM         = 1000;
inline constexpr int W_CAPACITY              = 500;
inline constexpr int W_COMPUTER              = 900;
inline constexpr int W_BUILDING_HARD         = 800;
inline constexpr int W_DIFF_BUILDING_ADJ_T   = 200;
inline constexpr int W_DIFF_BUILDING_ADJ_G   = 200;
inline constexpr int W_GROUP_BUILDING_CHANGES= 400;
inline constexpr int W_PREF_TIME             = 10;
inline constexpr int W_PREF_BUILDING         = 15;
inline constexpr int W_GAP                   = 5;
inline constexpr int W_GAP_BIG               = 150;
inline constexpr int MAX_GAP                 = 1;
