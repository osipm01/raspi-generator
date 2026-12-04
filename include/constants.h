#pragma once

#include <string_view>
#include <array>
#include <span>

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

struct ParityWeeksInfo {
    std::array<int, 2> weeks;
    int size;
};

inline constexpr ParityWeeksInfo parity_weeks(Parity p) {
    switch (p) {
        case Parity::Both: return { {0, 1}, 2 };
        case Parity::Odd:  return { {0},    1 };
        case Parity::Even: return { {1},    1 };
        default:           return { {},     0 };
    }
}

// Статическая таблица недель для возврата span без аллокации.
// Индекс — значение Parity (Both=0, Odd=1, Even=2).
inline constexpr std::array<std::array<int, 2>, 3> PARITY_WEEKS_TABLE = {{
    {{0, 1}},  // Both
    {{0, 0}},  // Odd
    {{1, 0}}   // Even
}};
inline constexpr std::array<int, 3> PARITY_WEEKS_SIZE = {{2, 1, 1}};

inline constexpr std::span<const int> parity_weeks_span(Parity p) {
    const size_t index = static_cast<size_t>(p);
    if (index >= PARITY_WEEKS_SIZE.size()) return {};
    return { PARITY_WEEKS_TABLE[index].data(),
             static_cast<size_t>(PARITY_WEEKS_SIZE[index]) };
}

inline constexpr std::string_view parity_label(Parity p) {
    switch (p) {
        case Parity::Both: return "Каждая";
        case Parity::Odd:  return "Нечётная";
        case Parity::Even: return "Чётная";
        default:           return "";
    }
}

inline constexpr std::string_view parity_short(Parity p) {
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

inline constexpr std::string_view kind_label(ClassKind k) {
    switch (k) {
        case ClassKind::Lecture:  return "Лекция";
        case ClassKind::Practice: return "Практика";
        case ClassKind::Lab:      return "Лабораторная";
        default:                  return "";
    }
}

inline constexpr std::string_view kind_short(ClassKind k) {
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
inline constexpr int building_ensemble_id(int building_id) {
    switch (building_id) {
        case 0: return 0;
        case 1: return 0;
        case 2: return 2;
        case 3: return 3;
        case 4: return 3;
        default: return -1;
    }
}

// ==========================================================
// Веса штрафов
// ==========================================================
inline constexpr int conflict_teacher_weight      = 1000;
inline constexpr int conflict_group_weight        = 1000;
inline constexpr int conflict_room_weight         = 1000;
inline constexpr int capacity_weight              = 500;
inline constexpr int computer_weight              = 900;
inline constexpr int building_hard_weight         = 800;
inline constexpr int diff_building_adj_t_weight   = 200;
inline constexpr int diff_building_adj_g_weight   = 200;
inline constexpr int group_building_changes_weight= 400;
inline constexpr int pref_time_weight             = 10;
inline constexpr int pref_building_weight         = 15;
inline constexpr int gap_weight                   = 5;
inline constexpr int gap_big_weight               = 150;
inline constexpr int max_gap                      = 1;
