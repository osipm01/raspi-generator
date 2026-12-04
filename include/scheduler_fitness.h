#pragma once

#include "scheduler_core.h"

inline FitnessResult evaluate(const Individual& individual, const SchedulerContext& ctx) {
    FitnessResult result;

    const int time_slots = 2 * TOTAL_SLOTS;
    const int room_count = static_cast<int>(ctx.rooms.size());
    const int teacher_count = static_cast<int>(ctx.teachers.size());
    const int group_count = static_cast<int>(ctx.groups.size());

    // Оптимизация: плоские массивы для отслеживания занятости.
    // Индекс = week * TOTAL_SLOTS + slot. Значение = lesson_id (или -1 если свободно)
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

    const int lesson_count = static_cast<int>(ctx.lessons.size());
    for (int i = 0; i < lesson_count; ++i) {
        if (i >= static_cast<int>(individual.size())) break;

        const auto& lesson = ctx.lessons[i];
        const int slot = individual[i].slot;
        const int room_id = individual[i].room_id;
        const int length = lesson.length;

        // --- 0. Валидация гена: защита от OOB в busy-массивах ---
        const bool is_valid =
            slot >= 0 && slot < TOTAL_SLOTS &&
            room_id >= 0 && room_id < room_count &&
            length >= 1 && length <= SLOTS_PER_DAY &&
            slot_time(ctx, slot) + length <= SLOTS_PER_DAY &&
            lesson.teacher_id >= 0 && lesson.teacher_id < teacher_count;

        if (!is_valid) {
            // Занятие физически не размещается — сильный штраф, в busy не пишем.
            result.score -= conflict_room_weight * 10;
            result.conflicts++;
            continue;
        }

        const auto& room = ctx.rooms[room_id];
        const int size = ctx.lesson_sizes[i];
        const int day_index = slot_day(ctx, slot);
        const int period_index = slot_time(ctx, slot);

        const auto weeks = lesson.weeks();

        // --- 1. Конфликты ---
        for (int w : weeks) {
            for (int s = slot; s < slot + length; ++s) {
                const int time_idx = w * TOTAL_SLOTS + s;

                if (teacher_busy[time_idx] != -1) {
                    result.score -= conflict_teacher_weight;
                    result.conflicts++;
                }
                teacher_busy[time_idx] = lesson.id;

                for (int gid : ctx.lesson_group_ids[i]) {
                    if (gid < 0 || gid >= group_count) {
                        result.score -= conflict_group_weight;
                        result.conflicts++;
                        continue;
                    }
                    if (group_busy[time_idx] != -1) {
                        result.score -= conflict_group_weight;
                        result.conflicts++;
                    }
                    group_busy[time_idx] = lesson.id;
                }

                if (room_busy[time_idx] != -1) {
                    result.score -= conflict_room_weight;
                    result.conflicts++;
                }
                room_busy[time_idx] = lesson.id;
            }
        }

        // --- 2. Вместимость ---
        if (room.capacity < size) {
            result.score -= capacity_weight;
            result.capacity++;
        }

        // --- 2.1 Компьютерный класс ---
        if (lesson.needs_computer && !room.is_computer) {
            result.score -= computer_weight;
            result.computer++;
        }

        // --- 3. Разрешённый корпус преподавателя ---
        // Пустое множество означает «разрешены все корпуса».
        const auto& teacher = ctx.teachers[lesson.teacher_id];
        if (!teacher.allowed_buildings.empty() &&
            teacher.allowed_buildings.find(room.building) == teacher.allowed_buildings.end()) {
            result.score -= building_hard_weight;
        }

        // --- 4. Предпочтения ---
        auto pref_it = teacher.preferred_slots.find(slot);
        if (pref_it != teacher.preferred_slots.end()) {
            result.score += pref_time_weight * pref_it->second;
            result.pref++;
        }
        if (teacher.preferred_building.has_value() && room.building == teacher.preferred_building.value()) {
            result.score += pref_building_weight;
            result.pref++;
        }

        // --- 5. Сбор данных по ансамблям для расчета окон ---
        for (int w : weeks) {
            teacher_day[lesson.teacher_id][w * DAYS + day_index].entries.push_back(
                {period_index, room.ensemble, length});
            for (int gid : ctx.lesson_group_ids[i]) {
                if (gid < 0 || gid >= group_count) continue;
                group_day[gid][w * DAYS + day_index].entries.push_back(
                    {period_index, room.ensemble, length});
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
                std::sort(day_sched.entries.begin(), day_sched.entries.end(),
                          [](const DayEntry& a, const DayEntry& b) {
                              return a.time < b.time;
                          });

                std::vector<int> seen_ensembles;
                seen_ensembles.reserve(day_sched.entries.size());

                const int n = static_cast<int>(day_sched.entries.size());
                for (int j = 0; j + 1 < n; ++j) {
                    const int time_start = day_sched.entries[j].time;
                    const int ensemble_start = day_sched.entries[j].ensemble;
                    const int length_start = day_sched.entries[j].length;

                    const int time_next = day_sched.entries[j + 1].time;
                    const int ensemble_next = day_sched.entries[j + 1].ensemble;

                    // Переход между ансамблями на соседних парах — штраф.
                    if (ensemble_start != ensemble_next &&
                        (time_next - (time_start + length_start)) == 0) {
                        result.score -= is_teacher ? diff_building_adj_t_weight
                                                   : diff_building_adj_g_weight;
                        local_adj++;
                    }

                    const int gap = time_next - (time_start + length_start);
                    if (gap > 0) {
                        result.score -= gap_weight * gap;
                        if (gap > max_gap) {
                            result.score -= gap_big_weight * (gap - max_gap);
                            local_gaps++;
                        }
                    }

                    // Подсчет смен ансамбля (только для групп)
                    if (!is_teacher) {
                        if (seen_ensembles.empty() || seen_ensembles.back() != ensemble_start) {
                            seen_ensembles.push_back(ensemble_start);
                        }
                    }
                }

                // Проверка последнего элемента для смены корпуса
                if (!is_teacher && !day_sched.entries.empty()) {
                    const int last_ensemble = day_sched.entries.back().ensemble;
                    if (seen_ensembles.empty() || seen_ensembles.back() != last_ensemble) {
                        seen_ensembles.push_back(last_ensemble);
                    }
                    const int changes = std::max(0, static_cast<int>(seen_ensembles.size()) - 1);
                    if (changes > 1) {
                        result.score -= group_building_changes_weight * (changes - 1);
                        local_extra_changes += (changes - 1);
                    }
                }
            }
        }
        out_adj = local_adj;
        out_gaps = local_gaps;
        if (!is_teacher) result.group_extra_changes = local_extra_changes;
    };

    process_schedule(teacher_day, true, result.teacher_adj, result.teacher_gaps);
    process_schedule(group_day, false, result.group_adj, result.group_gaps);

    return result;
}
