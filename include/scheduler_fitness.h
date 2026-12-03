#pragma once

#include "scheduler_core.h"

inline FitnessResult evaluate(const Individual& individual, const SchedulerContext& ctx) {
    int score = 0;
    int conflicts = 0;
    int capacity_count = 0;
    int computer_count = 0;
    int pref_count = 0;
    int teacher_gaps = 0;
    int group_gaps = 0;
    int teacher_adj = 0;
    int group_adj = 0;
    int group_extra_changes = 0;

    // Оптимизация: плоские массивы для отслеживания занятости.
    // Индекс = week * TOTAL_SLOTS + slot. Значение = lesson_id (или -1 если свободно)
    int time_slots = 2 * TOTAL_SLOTS;
    std::vector<int> teacher_busy(time_slots, -1);
    std::vector<int> group_busy(time_slots, -1);
    std::vector<int> room_busy(time_slots, -1);

    // Для расчета окон нам нужно хранить расписание по дням
    struct DayEntry { int time; int ensemble; int length; };

    struct PersonDaySchedule {
        std::vector<DayEntry> entries;
    };

    // [person_id][week * DAYS + day]
    std::vector<std::vector<PersonDaySchedule>> teacher_day(ctx.teachers.size(), std::vector<PersonDaySchedule>(2 * DAYS));
    std::vector<std::vector<PersonDaySchedule>> group_day(ctx.groups.size(), std::vector<PersonDaySchedule>(2 * DAYS));

    for (size_t i = 0; i < ctx.lessons.size(); ++i) {
        const auto& lesson = ctx.lessons[i];
        int slot = individual[i].slot;
        int room_id = individual[i].room_id;

        const auto& room = ctx.rooms[room_id];
        int size = ctx.lesson_sizes[i];
        int d = slot_day(ctx, slot);
        int t = slot_time(ctx, slot);

        auto weeks = lesson.weeks();

        // --- 1. Конфликты ---
        for (int w : weeks) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                int time_idx = w * TOTAL_SLOTS + s;

                if (teacher_busy[time_idx] != -1) {
                    score -= conflict_teacher_weight;
                    conflicts++;
                }
                teacher_busy[time_idx] = lesson.id;

                for (int gid : lesson.group_ids()) {
                    if (group_busy[time_idx] != -1) {
                        score -= conflict_group_weight;
                        conflicts++;
                    }
                    group_busy[time_idx] = lesson.id;
                }

                if (room_busy[time_idx] != -1) {
                    score -= conflict_room_weight;
                    conflicts++;
                }
                room_busy[time_idx] = lesson.id;
            }
        }

        // --- 2. Вместимость ---
        if (room.capacity < size) {
            score -= capacity_weight;
            capacity_count++;
        }

        // --- 2.1 Компьютерный класс ---
        if (lesson.needs_computer && !room.is_computer) {
            score -= computer_weight;
            computer_count++;
        }

        // --- 3. Разрешённый корпус преподавателя ---
        const auto& teacher = ctx.teachers[lesson.teacher_id];
        if (teacher.allowed_buildings.find(room.building) == teacher.allowed_buildings.end()) {
            score -= building_hard_weight;
        }

        // --- 4. Предпочтения ---
        auto pref_it = teacher.preferred_slots.find(slot);
        if (pref_it != teacher.preferred_slots.end()) {
            score += pref_time_weight * pref_it->second;
            pref_count++;
        }
        if (teacher.preferred_building.has_value() && room.building == teacher.preferred_building.value()) {
            score += pref_building_weight;
            pref_count++;
        }

        // --- 5. Сбор данных по ансамблям для расчета окон ---
        for (int w : weeks) {
            teacher_day[lesson.teacher_id][w * DAYS + d].entries.push_back({t, room.ensemble, lesson.length});
            for (int gid : lesson.group_ids()) {
                group_day[gid][w * DAYS + d].entries.push_back({t, room.ensemble, lesson.length});
            }
        }
    }

    // Лямбда для расчета штрафов за окна и смежные корпуса
    auto process_schedule = [&](std::vector<std::vector<PersonDaySchedule>>& person_day,
                                bool is_teacher, int& out_adj, int& out_gaps) {
        int local_adj = 0;
        int local_gaps = 0;
        int local_extra_changes = 0;

        for (auto& days : person_day) {
            for (auto& day_sched : days) {
                if (day_sched.entries.size() <= 1) continue;

                // Сортируем on-place, без копии
                std::sort(day_sched.entries.begin(), day_sched.entries.end(), [](const DayEntry& a, const DayEntry& b) {
                    return a.time < b.time;
                });

                std::vector<int> seen_ensembles;
                seen_ensembles.reserve(day_sched.entries.size());

                for (size_t i = 0; i < day_sched.entries.size() - 1; ++i) {
                    int t1 = day_sched.entries[i].time;
                    int b1 = day_sched.entries[i].ensemble;
                    int l1 = day_sched.entries[i].length;

                    int t2 = day_sched.entries[i+1].time;
                    int b2 = day_sched.entries[i+1].ensemble;

                    if (b1 != b2 && (t2 - (t1 + l1)) == 0) {
                        local_adj++;
                    }

                    int gap = t2 - (t1 + l1);
                    if (gap > 0) {
                        score -= gap_weight * gap;
                        if (gap > max_gap) {
                            score -= gap_big_weight * (gap - max_gap);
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
                if (!is_teacher && !day_sched.entries.empty()) {
                    int last_b = day_sched.entries.back().ensemble;
                    if (seen_ensembles.empty() || seen_ensembles.back() != last_b) {
                        seen_ensembles.push_back(last_b);
                    }
                    int changes = std::max(0, static_cast<int>(seen_ensembles.size()) - 1);
                    if (changes > 1) {
                        score -= group_building_changes_weight * (changes - 1);
                        local_extra_changes += (changes - 1);
                    }
                }
            }
        }
        out_adj = local_adj;
        out_gaps = local_gaps;
        if (!is_teacher) group_extra_changes = local_extra_changes;
    };

    process_schedule(teacher_day, true, teacher_adj, teacher_gaps);
    process_schedule(group_day, false, group_adj, group_gaps);

    return {score, conflicts, capacity_count, computer_count, pref_count,
            teacher_gaps, group_gaps, teacher_adj, group_adj, group_extra_changes};
}
