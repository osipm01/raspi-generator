#pragma once

#include <vector>
#include <random>
#include <algorithm>
#include <numeric>
#include <optional>
#include <string>
#include <iostream>
#include "constants.h"
#include "models.h"

// ==========================================================
// Представление особи (расписания)
// ==========================================================
// Для каждого занятия (индекс в векторе lessons): {slot, room_id}
using Individual = std::vector<std::pair<int, int>>;

// ==========================================================
// Статистика для отладки
// ==========================================================
struct FitnessStats {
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

struct FitnessResult {
    int score;
    FitnessStats stats;
};

// ==========================================================
// Контекст планировщика (аналог _CTX в Python)
// Хранит ссылки на данные и предвычисленные кэши для скорости
// ==========================================================
struct SchedulerContext {
    const std::vector<Teacher>& teachers;
    const std::vector<Group>& groups;
    const std::vector<Room>& rooms;
    const std::vector<Lesson>& lessons;

    // Кэши
    std::vector<int> lesson_sizes;
    std::vector<std::vector<int>> suitable_rooms; // suitable_rooms[lesson_index] = {room_ids}
    std::vector<std::vector<int>> rooms_by_ensemble; // rooms_by_ensemble[ensemble_id] = {room_ids}
    std::vector<int> comp_rooms;
    std::vector<int> reg_rooms;

    SchedulerContext(const std::vector<Teacher>& t, const std::vector<Group>& g,
                     const std::vector<Room>& r, const std::vector<Lesson>& l)
        : teachers(t), groups(g), rooms(r), lessons(l) {
        precompute();
    }

private:
    void precompute() {
        lesson_sizes.resize(lessons.size());
        suitable_rooms.resize(lessons.size());

        for (size_t i = 0; i < lessons.size(); ++i) {
            const auto& lesson = lessons[i];
            int size = 0;
            for (int gid : lesson.get_group_ids()) {
                // Находим группу по id (в реальном коде лучше иметь map id->index)
                // Для простоты здесь линейный поиск, или можно передать map
                for (const auto& g : groups) {
                    if (g.id == gid) size += g.size;
                }
            }
            lesson_sizes[i] = size;

            // Логика _suitable_rooms
            bool need_pc = lesson.needs_computer;
            std::vector<int> base;
            for (const auto& room : rooms) {
                if (room.capacity >= size && room.is_computer == need_pc) {
                    base.push_back(room.id);
                }
            }
            if (base.empty() && !need_pc) {
                for (const auto& room : rooms) {
                    if (room.capacity >= size) base.push_back(room.id);
                }
            }
            if (base.empty()) {
                for (const auto& room : rooms) {
                    if (room.is_computer == need_pc) base.push_back(room.id);
                }
            }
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
    }
};

// ==========================================================
// Вспомогательные функции
// ==========================================================
inline int slot_day(int s) { return s / SLOTS_PER_DAY; }
inline int slot_time(int s) { return s % SLOTS_PER_DAY; }

// ==========================================================
// Генерация данных (аналог generate_data)
// ==========================================================
struct GeneratedData {
    std::vector<Teacher> teachers;
    std::vector<Group> groups;
    std::vector<Room> rooms;
    std::vector<Lesson> lessons;
};

inline GeneratedData generate_data(int n_teachers = 50, int n_groups = 40, int n_rooms = 30,
                                   double computer_lesson_share = 0.15, double alt_week_share = 0.25,
                                   double lecture_share = 0.35, int max_stream = 4, unsigned int seed = 42) {
    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> dist_slots(0, TOTAL_SLOTS - 1);
    std::uniform_int_distribution<int> dist_pref(3, 5);
    std::uniform_int_distribution<int> dist_building(0, 4);
    std::uniform_int_distribution<int> dist_size(10, 120);
    std::uniform_int_distribution<int> dist_capacity_choice(0, 3);
    std::uniform_real_distribution<double> dist_prob(0.0, 1.0);
    std::uniform_int_distribution<int> dist_lessons(1, 3);
    std::uniform_int_distribution<int> dist_stream(1, max_stream);

    const int cap_choices[] = {30, 60, 90, 150};

    GeneratedData data;

    // Teachers
    for (int i = 0; i < n_teachers; ++i) {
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
    for (int i = 0; i < n_groups; ++i) {
        data.groups.push_back({i, "G" + std::to_string(i), dist_size(rng)});
    }

    // Rooms
    for (int i = 0; i < n_rooms; ++i) {
        Room r;
        r.id = i;
        r.building = i % 5;
        r.capacity = cap_choices[dist_capacity_choice(rng)];
        r.is_computer = ((i / 5) % 5) == 0;
        r.ensemble = (r.building == 0 || r.building == 1) ? 0 :
                     (r.building == 2) ? 2 : 3; // Аналог SYNTH_ENSEMBLE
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
                // Упрощенная логика выбора групп для потока
                std::vector<int> picked;
                int total_size = 0;
                // Перемешиваем индексы групп
                std::vector<int> g_indices(data.groups.size());
                std::iota(g_indices.begin(), g_indices.end(), 0);
                std::shuffle(g_indices.begin(), g_indices.end(), rng);

                for (int idx : g_indices) {
                    if (picked.size() >= stream_size) break;
                    if (!picked.empty() && total_size + data.groups[idx].size > max_cap) continue;
                    picked.push_back(data.groups[idx].id);
                    total_size += data.groups[idx].size;
                }
                if (!picked.empty()) {
                    l.group_id = picked[0];
                    l.extra_group_ids = std::vector<int>(picked.begin() + 1, picked.end());
                } else {
                    l.group_id = data.groups[0].id; // Fallback
                }
            } else {
                l.kind = dist_prob(rng) < 0.5 ? ClassKind::Practice : ClassKind::Lab;
                l.group_id = data.groups[dist_slots(rng) % n_groups].id;
            }
            data.lessons.push_back(std::move(l));
        }
    }
    return data;
}
