#pragma once

#include "scheduler_core.h"

inline FitnessResult evaluate(const Individual& individual, const SchedulerContext& ctx) {
    int score = 0;
    FitnessStats stats;

    // Оптимизация: плоские массивы для отслеживания занятости.
    // Индекс = week * TOTAL_SLOTS + slot. Значение = lesson_id (или -1 если свободно)
    int time_slots = 2 * TOTAL_SLOTS;
    std::vector<int> teacher_busy(time_slots, -1);
    std::vector<int> group_busy(time_slots, -1);
    std::vector<int> room_busy(time_slots, -1);

    // Для расчета окон нам нужно хранить расписание по дням
    // Структура: map<teacher_id, map<day, vector<{time, ensemble, length}>>>
    // Для скорости используем векторы, так как сущностей не так много
    struct DayEntry { int time; int ensemble; int length; };

    // Используем простые векторы и сортировку, как в Python
    struct PersonDaySchedule {
        std::vector<DayEntry> entries;
    };

    // [person_id][week * DAYS + day]
    std::vector<std::vector<PersonDaySchedule>> teacher_day(ctx.teachers.size(), std::vector<PersonDaySchedule>(2 * DAYS));
    std::vector<std::vector<PersonDaySchedule>> group_day(ctx.groups.size(), std::vector<PersonDaySchedule>(2 * DAYS));

    for (size_t i = 0; i < ctx.lessons.size(); ++i) {
        const auto& lesson = ctx.lessons[i];
        int slot = individual[i].first;
        int room_id = individual[i].second;

        const auto& room = ctx.rooms[room_id];
        int size = ctx.lesson_sizes[i];
        int d = slot_day(slot);
        int t = slot_time(slot);

        auto weeks = lesson.get_weeks();

        // --- 1. Конфликты ---
        for (int w : weeks) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                int time_idx = w * TOTAL_SLOTS + s;

                if (teacher_busy[time_idx] != -1) {
                    score -= W_CONFLICT_TEACHER;
                    stats.conflicts++;
                }
                teacher_busy[time_idx] = lesson.id;

                for (int gid : lesson.get_group_ids()) {
                    if (group_busy[time_idx] != -1) {
                        score -= W_CONFLICT_GROUP;
                        stats.conflicts++;
                    }
                    group_busy[time_idx] = lesson.id;
                }

                if (room_busy[time_idx] != -1) {
                    score -= W_CONFLICT_ROOM;
                    stats.conflicts++;
                }
                room_busy[time_idx] = lesson.id;
            }
        }

        // --- 2. Вместимость ---
        if (room.capacity < size) {
            score -= W_CAPACITY;
            stats.capacity++;
        }

        // --- 2.1 Компьютерный класс ---
        if (lesson.needs_computer && !room.is_computer) {
            score -= W_COMPUTER;
            stats.computer++;
        }

        // --- 3. Разрешённый корпус преподавателя ---
        const auto& teacher = ctx.teachers[lesson.teacher_id];
        if (teacher.allowed_buildings.find(room.building) == teacher.allowed_buildings.end()) {
            score -= W_BUILDING_HARD;
        }

        // --- 4. Предпочтения ---
        auto pref_it = teacher.preferred_slots.find(slot);
        if (pref_it != teacher.preferred_slots.end()) {
            score += W_PREF_TIME * pref_it->second;
            stats.pref++;
        }
        if (teacher.preferred_building.has_value() && room.building == teacher.preferred_building.value()) {
            score += W_PREF_BUILDING;
            stats.pref++;
        }

        // --- 5. Сбор данных по ансамблям для расчета окон ---
        for (int w : weeks) {
            teacher_day[lesson.teacher_id][w * DAYS + d].entries.push_back({t, room.ensemble, lesson.length});
            for (int gid : lesson.get_group_ids()) {
                group_day[gid][w * DAYS + d].entries.push_back({t, room.ensemble, lesson.length});
            }
        }
    }

    // Лямбда для расчета штрафов за окна и смежные корпуса (избегаем дублирования кода)
    auto process_schedule = [&](const std::vector<std::vector<PersonDaySchedule>>& person_day,
                                bool is_teacher, int& out_adj, int& out_gaps) {
        int local_adj = 0;
        int local_gaps = 0;
        int local_extra_changes = 0; // Только для групп

        for (const auto& days : person_day) {
            for (const auto& day_sched : days) {
                if (day_sched.entries.size() <= 1) continue;

                auto entries = day_sched.entries;
                std::sort(entries.begin(), entries.end(), [](const DayEntry& a, const DayEntry& b) {
                    return a.time < b.time;
                });

                std::vector<int> seen_ensembles;
                for (size_t i = 0; i < entries.size() - 1; ++i) {
                    int t1 = entries[i].time;
                    int b1 = entries[i].ensemble;
                    int l1 = entries[i].length;

                    int t2 = entries[i+1].time;
                    int b2 = entries[i+1].ensemble;

                    if (b1 != b2 && (t2 - (t1 + l1)) == 0) {
                        local_adj++;
                    }

                    int gap = t2 - (t1 + l1);
                    if (gap > 0) {
                        score -= W_GAP * gap;
                        if (gap > MAX_GAP) {
                            score -= W_GAP_BIG * (gap - MAX_GAP);
                            local_gaps++;
                        }
                    }

                    // Подсчет смен ансамбля (только для групп)
                    if (!is_teacher) {
                        if (seen_ensembles.empty() || seen_ensembles.back() != b1) {
                            seen_ensembles.push_back(b1);
                        }
                    }
                }
                // Проверка последнего элемента для смены корпуса
                if (!is_teacher && !entries.empty()) {
                    int last_b = entries.back().ensemble;
                    if (seen_ensembles.empty() || seen_ensembles.back() != last_b) {
                        seen_ensembles.push_back(last_b);
                    }
                    int changes = std::max(0, (int)seen_ensembles.size() - 1);
                    if (changes > 1) {
                        score -= W_GROUP_BUILDING_CHANGES * (changes - 1);
                        local_extra_changes += (changes - 1);
                    }
                }
            }
        }
        out_adj = local_adj;
        out_gaps = local_gaps;
        if (!is_teacher) stats.group_extra_changes = local_extra_changes;
    };

    process_schedule(teacher_day, true, stats.teacher_adj, stats.teacher_gaps);
    process_schedule(group_day, false, stats.group_adj, stats.group_gaps);

    return {score, stats};
}
