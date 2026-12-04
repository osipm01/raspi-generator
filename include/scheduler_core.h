#pragma once

#include <vector>
#include <random>
#include <algorithm>
#include <numeric>
#include <optional>
#include <string>
#include <iostream>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include "constants.h"
#include "models.h"

// ==========================================================
// Представление особи (расписания)
// ==========================================================
struct Assignment {
    int slot;
    int room_id;
};
using Individual = std::vector<Assignment>;

// ==========================================================
// Статистика для отладки
// ==========================================================
struct FitnessResult {
    int score = 0;
    int conflicts = 0;
    int capacity = 0;
    int computer = 0;
    int pref = 0;
    int teacher_gaps = 0;
    int group_gaps = 0;
    int teacher_adj = 0;
    int group_adj = 0;
    int group_extra_changes = 0;
};

// ==========================================================
// Контекст планировщика (аналог _CTX в Python)
// ==========================================================
struct SchedulerContext {
    const std::vector<Teacher>& teachers;
    const std::vector<Group>& groups;
    const std::vector<Room>& rooms;
    const std::vector<Lesson>& lessons;

    // Кэши
    std::vector<int> lesson_sizes;
    std::vector<std::vector<int>> lesson_group_ids;
    std::vector<std::vector<int>> suitable_rooms;
    std::vector<std::vector<int>> rooms_by_ensemble;
    std::vector<int> comp_rooms;
    std::vector<int> reg_rooms;

    // Быстрый lookup group_id -> size
    std::unordered_map<int, int> group_id_to_size;

    // Предвычисленные таблицы slot_day и slot_time (индекс = slot)
    std::array<int, TOTAL_SLOTS> slot_day_table;
    std::array<int, TOTAL_SLOTS> slot_time_table;

    SchedulerContext(const std::vector<Teacher>& t, const std::vector<Group>& g,
                     const std::vector<Room>& r, const std::vector<Lesson>& l)
        : teachers(t), groups(g), rooms(r), lessons(l) {
        precompute();
    }

private:
    void precompute() {
        lesson_sizes.resize(lessons.size());
        lesson_group_ids.resize(lessons.size());
        suitable_rooms.resize(lessons.size());

        // Быстрый lookup group_id -> size
        for (const auto& g : groups) {
            group_id_to_size[g.id] = g.size;
        }

        const int lesson_count = static_cast<int>(lessons.size());
        for (int i = 0; i < lesson_count; ++i) {
            const auto& lesson = lessons[i];

            // Группы пары берём напрямую из полей, а не из кэша Lesson:
            // контекст не зависит от того, вызвал ли вызывающий rebuild_group_ids().
            std::vector<int>& ids = lesson_group_ids[i];
            ids.clear();
            ids.reserve(1 + static_cast<size_t>(lesson.extra_group_ids.size()));
            ids.push_back(lesson.group_id);
            ids.insert(ids.end(), lesson.extra_group_ids.begin(), lesson.extra_group_ids.end());

            int size = 0;
            for (int gid : ids) {
                auto it = group_id_to_size.find(gid);
                if (it != group_id_to_size.end()) {
                    size += it->second;
                }
            }
            lesson_sizes[i] = size;

            const std::unordered_set<int>* allowed = nullptr;
            if (lesson.teacher_id >= 0 &&
                lesson.teacher_id < static_cast<int>(teachers.size())) {
                const auto& set = teachers[lesson.teacher_id].allowed_buildings;
                if (!set.empty()) allowed = &set;
            }

            auto is_allowed = [&](const Room& room) {
                return allowed == nullptr || allowed->count(room.building) > 0;
            };

            // Логика _suitable_rooms: каскад ослаблений.
            bool need_pc = lesson.needs_computer;
            std::vector<int> base;
            for (const auto& room : rooms) {
                if (room.capacity >= size && room.is_computer == need_pc && is_allowed(room)) {
                    base.push_back(room.id);
                }
            }
            if (base.empty() && !need_pc) {
                for (const auto& room : rooms) {
                    if (room.capacity >= size && is_allowed(room)) base.push_back(room.id);
                }
            }
            if (base.empty()) {
                for (const auto& room : rooms) {
                    if (room.is_computer == need_pc && is_allowed(room)) base.push_back(room.id);
                }
            }
            if (base.empty() && allowed != nullptr) {
                for (const auto& room : rooms) {
                    if (is_allowed(room)) base.push_back(room.id);
                }
            }
            // Последний фолбэк: если в разрешённых корпусах вообще нет аудиторий,
            // лучше поставить в любую со штрафом, чем оставить без аудитории.
            if (base.empty()) {
                for (const auto& room : rooms) base.push_back(room.id);
            }
            suitable_rooms[i] = std::move(base);
        }

        // Группировка по ансамблям
        int max_ens = 0;
        for (const auto& r : rooms) max_ens = std::max(max_ens, r.ensemble);
        rooms_by_ensemble.resize(max_ens + 1);
        for (const auto& r : rooms) {
            rooms_by_ensemble[r.ensemble].push_back(r.id);
            if (r.is_computer) comp_rooms.push_back(r.id);
            else reg_rooms.push_back(r.id);
        }

        // Предвычисление таблиц slot_day и slot_time
        for (int s = 0; s < TOTAL_SLOTS; ++s) {
            slot_day_table[s] = s / SLOTS_PER_DAY;
            slot_time_table[s] = s % SLOTS_PER_DAY;
        }
    }
};

// ==========================================================
// Вспомогательные функции (используют предвычисленные таблицы)
// ==========================================================
inline int slot_day(const SchedulerContext& ctx, int s) { return ctx.slot_day_table[s]; }
inline int slot_time(const SchedulerContext& ctx, int s) { return ctx.slot_time_table[s]; }

// ==========================================================
// Генерация данных (аналог generate_data)
// ==========================================================
struct GeneratedData {
    std::vector<Teacher> teachers;
    std::vector<Group> groups;
    std::vector<Room> rooms;
    std::vector<Lesson> lessons;
};

inline GeneratedData generate_data(int teachers_count = 50, int groups_count = 40, int rooms_count = 30,
                                   double computer_lesson_share = 0.15, double alt_week_share = 0.25,
                                   double lecture_share = 0.35, int max_stream = 4, unsigned int seed = 42) {
    GeneratedData data;
    if (teachers_count <= 0 || groups_count <= 0 || rooms_count <= 0 || max_stream <= 0) {
        return data;
    }

    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> dist_slots(0, TOTAL_SLOTS - 1);
    std::uniform_int_distribution<int> dist_pref(3, 5);
    std::uniform_int_distribution<int> dist_building(0, 4);
    std::uniform_int_distribution<int> dist_size(10, 120);
    std::uniform_int_distribution<int> dist_capacity_choice(0, 3);
    std::uniform_real_distribution<double> dist_prob(0.0, 1.0);
    std::uniform_int_distribution<int> dist_lessons(1, 3);
    std::uniform_int_distribution<int> dist_stream(1, max_stream);
    std::uniform_int_distribution<int> dist_group(0, groups_count - 1);

    const int cap_choices[] = {30, 60, 90, 150};

    data.teachers.reserve(teachers_count);
    data.groups.reserve(groups_count);
    data.rooms.reserve(rooms_count);

    // Teachers
    for (int i = 0; i < teachers_count; ++i) {
        Teacher t;
        t.id = i;
        t.name = "T" + std::to_string(i);
        for (int j = 0; j < 3; ++j) {
            t.preferred_slots[dist_slots(rng)] = dist_pref(rng);
        }
        if (dist_prob(rng) < 0.5) {
            t.preferred_building = dist_building(rng);
        }
        data.teachers.push_back(std::move(t));
    }

    // Groups
    for (int i = 0; i < groups_count; ++i) {
        data.groups.emplace_back(i, "G" + std::to_string(i), dist_size(rng));
    }

    // Rooms
    for (int i = 0; i < rooms_count; ++i) {
        Room r;
        r.id = i;
        r.building = i % 5;
        r.capacity = cap_choices[dist_capacity_choice(rng)];
        r.is_computer = ((i / 5) % 5) == 0;
        int ens = building_ensemble_id(r.building);
        r.ensemble = ens >= 0 ? ens : r.building;
        data.rooms.push_back(std::move(r));
    }

    int max_cap = 0;
    for (const auto& r : data.rooms) max_cap = std::max(max_cap, r.capacity);

    // Lessons
    int lid = 0;
    for (const auto& t : data.teachers) {
        int num_lessons = dist_lessons(rng);
        for (int k = 0; k < num_lessons; ++k) {
            Lesson l;
            l.id = lid++;
            l.teacher_id = t.id;
            l.length = 1;
            l.needs_computer = dist_prob(rng) < computer_lesson_share;

            if (dist_prob(rng) < alt_week_share) {
                l.parity = dist_prob(rng) < 0.5 ? Parity::Odd : Parity::Even;
            } else {
                l.parity = Parity::Both;
            }

            if (dist_prob(rng) < lecture_share) {
                l.kind = ClassKind::Lecture;
                int stream_size = dist_stream(rng);
                std::vector<int> picked;
                int total_size = 0;
                std::vector<int> g_indices(groups_count);
                std::iota(g_indices.begin(), g_indices.end(), 0);
                std::shuffle(g_indices.begin(), g_indices.end(), rng);

                for (int idx : g_indices) {
                    if (picked.size() >= static_cast<size_t>(stream_size)) break;
                    if (!picked.empty() && total_size + data.groups[idx].size > max_cap) continue;
                    picked.push_back(data.groups[idx].id);
                    total_size += data.groups[idx].size;
                }
                if (!picked.empty()) {
                    l.group_id = picked[0];
                    l.extra_group_ids = std::vector<int>(picked.begin() + 1, picked.end());
                } else {
                    l.group_id = data.groups[0].id;
                }
            } else {
                l.kind = dist_prob(rng) < 0.5 ? ClassKind::Practice : ClassKind::Lab;
                l.group_id = data.groups[dist_group(rng)].id;
            }
            l.rebuild_group_ids();
            data.lessons.push_back(std::move(l));
        }
    }
    return data;
}
