#pragma once

#include <string>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <optional>
#include "constants.h"

// ==========================================================
// Преподаватель
// ==========================================================
struct Teacher {
    int id;
    std::string name;

    // Словарь предпочтений: слот -> вес предпочтения
    // Если слотов всего 30, можно использовать std::array<int, 30> для эффективности
    std::unordered_map<int, int> preferred_slots;

    // Предпочитаемый корпус (если есть)
    std::optional<int> preferred_building;

    // Разрешенные корпуса (по умолчанию все 5)
    std::unordered_set<int> allowed_buildings{0, 1, 2, 3, 4};

    // Конструктор по умолчанию
    Teacher() = default;

    // Конструктор с параметрами
    Teacher(int id, std::string name,
            std::unordered_map<int, int> preferred_slots = {},
            std::optional<int> preferred_building = std::nullopt,
            std::unordered_set<int> allowed_buildings = {0, 1, 2, 3, 4})
        : id(id)
        , name(std::move(name))
        , preferred_slots(std::move(preferred_slots))
        , preferred_building(preferred_building)
        , allowed_buildings(std::move(allowed_buildings)) {}
};

// ==========================================================
// Группа студентов
// ==========================================================
struct Group {
    int id;
    std::string name;
    int size;

    Group() = default;
    Group(int id, std::string name, int size)
        : id(id), name(std::move(name)), size(size) {}
};

// ==========================================================
// Аудитория
// ==========================================================
struct Room {
    int id;
    int building;
    int capacity;
    bool is_computer;
    std::string name;
    std::string building_name;
    int ensemble;

    Room() = default;

    // Конструктор с параметрами (аналог __post_init__)
    Room(int id, int building, int capacity,
         bool is_computer = false,
         std::string name = "",
         std::string building_name = "",
         int ensemble = -1)
        : id(id)
        , building(building)
        , capacity(capacity)
        , is_computer(is_computer)
        , name(std::move(name))
        , building_name(std::move(building_name))
        , ensemble(ensemble < 0 ? building : ensemble) {}  // Логика из __post_init__
};

// ==========================================================
// Занятие (пара)
// ==========================================================
struct Lesson {
    int id;
    int teacher_id;
    int group_id;                      // Основная группа
    int length;
    bool needs_computer;
    Parity parity;                     // Используем enum из constants.h
    ClassKind kind;                    // Используем enum из constants.h
    std::vector<int> extra_group_ids;  // Остальные группы потоковой лекции

    Lesson() = default;

    Lesson(int id, int teacher_id, int group_id,
           int length = 1,
           bool needs_computer = false,
           Parity parity = Parity::Both,
           ClassKind kind = ClassKind::Practice,
           std::vector<int> extra_group_ids = {})
        : id(id)
        , teacher_id(teacher_id)
        , group_id(group_id)
        , length(length)
        , needs_computer(needs_computer)
        , parity(parity)
        , kind(kind)
        , extra_group_ids(std::move(extra_group_ids)) {}

    // Все группы пары (аналог @property group_ids)
    std::vector<int> get_group_ids() const {
        std::vector<int> result;
        result.reserve(1 + extra_group_ids.size());
        result.push_back(group_id);
        result.insert(result.end(), extra_group_ids.begin(), extra_group_ids.end());
        return result;
    }

    // Индексы недель (аналог @property weeks)
    std::vector<int> get_weeks() const {
        auto info = get_parity_weeks(parity);
        return std::vector<int>(info.weeks.begin(), info.weeks.begin() + info.size);
    }
};
