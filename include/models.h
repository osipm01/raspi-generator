#pragma once

#include <string>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <optional>
#include <span>
#include "constants.h"

// ==========================================================
// Преподаватель
// ==========================================================
struct Teacher {
    int id;
    std::string name;

    std::unordered_map<int, int> preferred_slots;
    std::optional<int> preferred_building;
    std::unordered_set<int> allowed_buildings{0, 1, 2, 3, 4};

    Teacher() = default;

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
        , ensemble(ensemble < 0 ? building : ensemble) {}
};

// ==========================================================
// Занятие (пара)
// ==========================================================
struct Lesson {
    int id;
    int teacher_id;
    int group_id;
    int length;
    bool needs_computer;
    Parity parity;
    ClassKind kind;
    std::vector<int> extra_group_ids;

    // Кэш для group_ids() — избегает аллокации в hot path.
    mutable std::vector<int> _group_ids_cache;
    mutable bool _group_ids_dirty = true;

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
        , extra_group_ids(std::move(extra_group_ids))
        , _group_ids_dirty(true) {}

    // Все группы пары — возвращает span без аллокации (кэширует результат).
    std::span<const int> group_ids() const {
        if (_group_ids_dirty) {
            _group_ids_cache.clear();
            _group_ids_cache.reserve(1 + extra_group_ids.size());
            _group_ids_cache.push_back(group_id);
            _group_ids_cache.insert(_group_ids_cache.end(), extra_group_ids.begin(), extra_group_ids.end());
            _group_ids_dirty = false;
        }
        return _group_ids_cache;
    }

    // Индексы недель — без аллокации.
    std::vector<int> weeks() const {
        auto info = parity_weeks(parity);
        return std::vector<int>(info.weeks.begin(), info.weeks.begin() + info.size);
    }
};
