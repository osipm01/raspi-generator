#pragma once

#include "scheduler_fitness.h"
#include <thread>
#include <mutex>
#include <iostream>

// ==========================================================
// ВСПОМОГАТЕЛЬНЫЕ ФУНКЦИИ
// ==========================================================

// Проверяет, разрешён ли преподавателю корпус аудитории.
inline bool is_room_allowed_for_lesson(const SchedulerContext& ctx,
                                       const Lesson& lesson,
                                       const Room& room) {
    if (lesson.teacher_id < 0 ||
        lesson.teacher_id >= static_cast<int>(ctx.teachers.size())) {
        return true;
    }
    const auto& allowed = ctx.teachers[lesson.teacher_id].allowed_buildings;
    return allowed.empty() || allowed.count(room.building) > 0;
}

// ==========================================================
// REPAIR ОПЕРАТОРЫ
// ==========================================================

// 1. Исправление ансамблей групп (не более 1 смены ансамбля в день)
inline Individual repair_group_buildings(Individual ind, const SchedulerContext& ctx, std::mt19937& rng) {
    const int time_slots = 2 * TOTAL_SLOTS;
    const int room_count = static_cast<int>(ctx.rooms.size());

    std::vector<std::vector<bool>> room_busy(room_count, std::vector<bool>(time_slots, false));

    const int lesson_count = static_cast<int>(ctx.lessons.size());
    const int ind_count = static_cast<int>(ind.size());
    for (int i = 0; i < lesson_count && i < ind_count; ++i) {
        const int slot = ind[i].slot;
        const int room_id = ind[i].room_id;
        if (room_id < 0 || room_id >= room_count) continue;
        const auto& lesson = ctx.lessons[i];
        if (slot < 0 || slot >= TOTAL_SLOTS) continue;
        if (slot_time(ctx, slot) + lesson.length > SLOTS_PER_DAY) continue;
        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                room_busy[room_id][w * TOTAL_SLOTS + s] = true;
            }
        }
    }

    // Группируем индексы занятий по (group_id, week, day).
    std::unordered_map<size_t, std::vector<int>> group_day_lessons;
    const int lesson_count2 = static_cast<int>(ctx.lessons.size());
    const int ind_count2 = static_cast<int>(ind.size());
    for (int i = 0; i < lesson_count2 && i < ind_count2; ++i) {
        const int slot = ind[i].slot;
        if (slot < 0 || slot >= TOTAL_SLOTS) continue;
        const int day_index = slot_day(ctx, slot);
        const auto& lesson = ctx.lessons[i];
        for (int w : lesson.weeks()) {
            for (int gid : ctx.lesson_group_ids[i]) {
                if (gid < 0) continue;
                const size_t key = static_cast<size_t>(gid) * (2 * DAYS) +
                                   static_cast<size_t>(w * DAYS + day_index);
                group_day_lessons[key].push_back(static_cast<int>(i));
            }
        }
    }

    for (auto& [key, idxs] : group_day_lessons) {
        if (idxs.size() <= 1) continue;

        // Считаем частоту ансамблей
        std::unordered_map<int, int> ensemble_frequency;
        for (int i : idxs) {
            const int room_id = ind[i].room_id;
            if (room_id < 0 || room_id >= room_count) continue;
            ensemble_frequency[ctx.rooms[room_id].ensemble]++;
        }

        // Сортируем ансамбли по убыванию частоты
        std::vector<std::pair<int, int>> ensembles_by_popularity(
            ensemble_frequency.begin(), ensemble_frequency.end());
        std::sort(ensembles_by_popularity.begin(), ensembles_by_popularity.end(),
                  [](const auto& a, const auto& b) { return a.second > b.second; });

        int dominant_ensemble = -1;
        for (const auto& [ensemble, count] : ensembles_by_popularity) {
            if (ensemble < 0 || ensemble >= static_cast<int>(ctx.rooms_by_ensemble.size())) continue;

            bool is_feasible = true;
            for (int i : idxs) {
                const auto& lesson = ctx.lessons[i];
                const int size = ctx.lesson_sizes[i];
                bool has_suitable_room = false;

                for (int room_id : ctx.rooms_by_ensemble[ensemble]) {
                    const auto& room = ctx.rooms[room_id];
                    if (room.capacity >= size &&
                        room.is_computer == lesson.needs_computer &&
                        is_room_allowed_for_lesson(ctx, lesson, room)) {
                        has_suitable_room = true;
                        break;
                    }
                }
                if (!has_suitable_room) {
                    for (int room_id : ctx.rooms_by_ensemble[ensemble]) {
                        const auto& room = ctx.rooms[room_id];
                        if (room.capacity >= size &&
                            is_room_allowed_for_lesson(ctx, lesson, room)) {
                            has_suitable_room = true;
                            break;
                        }
                    }
                }
                if (!has_suitable_room) { is_feasible = false; break; }
            }
            if (is_feasible) {
                dominant_ensemble = ensemble;
                break;
            }
        }

        if (dominant_ensemble == -1) continue;

        // Переносим занятия в главный ансамбль
        for (int i : idxs) {
            const int slot = ind[i].slot;
            const int old_room_id = ind[i].room_id;
            if (old_room_id < 0 || old_room_id >= room_count) continue;
            if (slot < 0 || slot >= TOTAL_SLOTS) continue;
            if (ctx.rooms[old_room_id].ensemble == dominant_ensemble) continue;

            const auto& lesson = ctx.lessons[i];
            if (slot_time(ctx, slot) + lesson.length > SLOTS_PER_DAY) continue;
            const int size = ctx.lesson_sizes[i];

            std::vector<int> candidates;
            for (int room_id : ctx.rooms_by_ensemble[dominant_ensemble]) {
                const auto& room = ctx.rooms[room_id];
                if (room.capacity < size) continue;
                if (room.is_computer != lesson.needs_computer) continue;
                if (!is_room_allowed_for_lesson(ctx, lesson, room)) continue;

                bool is_free = true;
                for (int w : lesson.weeks()) {
                    for (int s = slot; s < slot + lesson.length; ++s) {
                        if (room_busy[room_id][w * TOTAL_SLOTS + s]) {
                            is_free = false;
                            break;
                        }
                    }
                    if (!is_free) break;
                }
                if (is_free) candidates.push_back(room_id);
            }

            if (candidates.empty()) continue;

            std::uniform_int_distribution<size_t> dist_candidate_room(0, candidates.size() - 1);
            const int new_room_id = candidates[dist_candidate_room(rng)];

            for (int w : lesson.weeks()) {
                for (int s = slot; s < slot + lesson.length; ++s) {
                    room_busy[old_room_id][w * TOTAL_SLOTS + s] = false;
                    room_busy[new_room_id][w * TOTAL_SLOTS + s] = true;
                }
            }
            ind[i].room_id = new_room_id;
        }
    }
    return ind;
}

// 2. Исправление конфликтов (жадный алгоритм)
inline Individual repair_conflicts(Individual ind, const SchedulerContext& ctx, std::mt19937& rng) {
    const int time_slots = 2 * TOTAL_SLOTS;
    const int room_count = static_cast<int>(ctx.rooms.size());
    const int teacher_count = static_cast<int>(ctx.teachers.size());
    const int group_count = static_cast<int>(ctx.groups.size());

    std::vector<std::vector<int>> teacher_busy(teacher_count, std::vector<int>(time_slots, -1));
    std::vector<std::vector<int>> group_busy(group_count, std::vector<int>(time_slots, -1));
    std::vector<std::vector<int>> room_busy(room_count, std::vector<int>(time_slots, -1));

    auto clear_place = [&](int lesson_idx, int slot, int room_id) {
        const auto& lesson = ctx.lessons[lesson_idx];
        if (slot < 0 || slot >= TOTAL_SLOTS) return;
        if (slot_time(ctx, slot) + lesson.length > SLOTS_PER_DAY) return;
        if (room_id < 0 || room_id >= room_count) return;
        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                const int time_idx = w * TOTAL_SLOTS + s;
                if (teacher_busy[lesson.teacher_id][time_idx] == lesson.id) {
                    teacher_busy[lesson.teacher_id][time_idx] = -1;
                }
                for (int gid : ctx.lesson_group_ids[lesson_idx]) {
                    if (gid < 0 || gid >= group_count) continue;
                    if (group_busy[gid][time_idx] == lesson.id) group_busy[gid][time_idx] = -1;
                }
                if (room_busy[room_id][time_idx] == lesson.id) room_busy[room_id][time_idx] = -1;
            }
        }
    };

    const int lesson_count3 = static_cast<int>(ctx.lessons.size());
    const int ind_count3 = static_cast<int>(ind.size());
    for (int i = 0; i < lesson_count3 && i < ind_count3; ++i) {
        const int slot = ind[i].slot;
        const int room_id = ind[i].room_id;
        if (slot < 0 || slot >= TOTAL_SLOTS) continue;
        if (room_id < 0 || room_id >= room_count) continue;

        const auto& lesson = ctx.lessons[i];
        if (lesson.teacher_id < 0 || lesson.teacher_id >= teacher_count) continue;
        if (slot_time(ctx, slot) + lesson.length > SLOTS_PER_DAY) continue;

        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                const int time_idx = w * TOTAL_SLOTS + s;
                teacher_busy[lesson.teacher_id][time_idx] = lesson.id;
                for (int gid : ctx.lesson_group_ids[i]) {
                    if (gid < 0 || gid >= group_count) continue;
                    group_busy[gid][time_idx] = lesson.id;
                }
                room_busy[room_id][time_idx] = lesson.id;
            }
        }
    }

    auto is_free = [&](int lesson_idx, int slot, int room_id) {
        const auto& lesson = ctx.lessons[lesson_idx];
        if (slot < 0 || slot >= TOTAL_SLOTS) return false;
        if (slot_time(ctx, slot) + lesson.length > SLOTS_PER_DAY) return false;
        if (room_id < 0 || room_id >= room_count) return false;

        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                const int time_idx = w * TOTAL_SLOTS + s;
                if (teacher_busy[lesson.teacher_id][time_idx] != -1 &&
                    teacher_busy[lesson.teacher_id][time_idx] != lesson.id) return false;
                for (int gid : ctx.lesson_group_ids[lesson_idx]) {
                    if (gid < 0 || gid >= group_count) continue;
                    if (group_busy[gid][time_idx] != -1 &&
                        group_busy[gid][time_idx] != lesson.id) return false;
                }
                if (room_busy[room_id][time_idx] != -1 &&
                    room_busy[room_id][time_idx] != lesson.id) return false;
            }
        }
        return true;
    };

    auto place = [&](int lesson_idx, int slot, int room_id) {
        const int old_room = ind[lesson_idx].room_id;
        const int old_slot = ind[lesson_idx].slot;

        if (old_room >= 0 && old_room < room_count && old_slot >= 0 && old_slot < TOTAL_SLOTS) {
            clear_place(lesson_idx, old_slot, old_room);
        }

        ind[lesson_idx] = {slot, room_id};

        const auto& lesson = ctx.lessons[lesson_idx];
        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                const int time_idx = w * TOTAL_SLOTS + s;
                teacher_busy[lesson.teacher_id][time_idx] = lesson.id;
                for (int gid : ctx.lesson_group_ids[lesson_idx]) {
                    if (gid < 0 || gid >= group_count) continue;
                    group_busy[gid][time_idx] = lesson.id;
                }
                room_busy[room_id][time_idx] = lesson.id;
            }
        }
    };

    std::vector<int> order(ctx.lessons.size());
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), rng);

    for (int i : order) {
        if (i < 0 || static_cast<size_t>(i) >= ind.size()) continue;

        const int slot = ind[i].slot;
        const int room_id = ind[i].room_id;
        const auto& lesson = ctx.lessons[i];
        if (lesson.teacher_id < 0 || lesson.teacher_id >= teacher_count) continue;

        if (is_free(i, slot, room_id)) continue;

        bool placed = false;

        for (int candidate_room : ctx.suitable_rooms[i]) {
            if (is_free(i, slot, candidate_room)) {
                place(i, slot, candidate_room);
                placed = true;
                break;
            }
        }
        if (placed) continue;

        std::vector<int> slots(TOTAL_SLOTS);
        std::iota(slots.begin(), slots.end(), 0);
        std::shuffle(slots.begin(), slots.end(), rng);

        for (int new_slot : slots) {
            for (int candidate_room : ctx.suitable_rooms[i]) {
                if (is_free(i, new_slot, candidate_room)) {
                    place(i, new_slot, candidate_room);
                    placed = true;
                    break;
                }
            }
            if (placed) break;
        }
    }

    return ind;
}

// ==========================================================
// ГЕНЕТИЧЕСКИЕ ОПЕРАТОРЫ
// ==========================================================

inline Individual random_individual(const SchedulerContext& ctx, std::mt19937& rng) {
    const int n = static_cast<int>(ctx.lessons.size());
    Individual ind(n);
    std::uniform_int_distribution<int> dist_slot(0, TOTAL_SLOTS - 1);

    for (int i = 0; i < n; ++i) {
        const int slot = dist_slot(rng);
        const auto& suitable = ctx.suitable_rooms[i];
        if (suitable.empty()) {
            // Нет подходящих аудиторий — ставим любую (будет штраф capacity).
            ind[i] = {slot, 0};
        } else {
            std::uniform_int_distribution<int> dist_room(0, static_cast<int>(suitable.size()) - 1);
            ind[i] = {slot, suitable[dist_room(rng)]};
        }
    }
    return ind;
}

inline void crossover(const Individual& p1, const Individual& p2,
                      Individual& c1, Individual& c2, std::mt19937& rng) {
    const size_t n = p1.size();
    if (n < 2 || p2.size() != n) {
        c1 = p1;
        c2 = p2;
        return;
    }

    std::uniform_int_distribution<size_t> dist(1, n - 1);
    const size_t point = dist(rng);

    c1.resize(n);
    c2.resize(n);
    std::copy(p1.begin(), p1.begin() + point, c1.begin());
    std::copy(p2.begin() + point, p2.end(), c1.begin() + point);

    std::copy(p2.begin(), p2.begin() + point, c2.begin());
    std::copy(p1.begin() + point, p1.end(), c2.begin() + point);
}

inline void mutate(Individual& ind, const SchedulerContext& ctx, double rate, std::mt19937& rng) {
    std::uniform_real_distribution<double> dist_prob(0.0, 1.0);
    std::uniform_int_distribution<int> dist_slot(0, TOTAL_SLOTS - 1);
    const int n = static_cast<int>(ind.size());

    for (int i = 0; i < n; ++i) {
        if (dist_prob(rng) >= rate) continue;

        if (dist_prob(rng) < 0.6) {
            ind[i].slot = dist_slot(rng);
        } else {
            const auto& suitable = ctx.suitable_rooms[i];
            if (!suitable.empty()) {
                std::uniform_int_distribution<size_t> dist_room(0, suitable.size() - 1);
                ind[i].room_id = suitable[dist_room(rng)];
            }
        }
    }
}

// ==========================================================
// ОСНОВНОЙ ЦИКЛ ГА
// ==========================================================

struct GAResult {
    Individual best_individual;
    int best_score = 0;
    FitnessResult best_stats;
};

inline GAResult run_ga(const SchedulerContext& ctx,
                       int pop_size = 60, int generations = 300, int elite = 4,
                       double mutation_rate = 0.05, unsigned int seed = 1, bool verbose = true) {

    GAResult empty_result;
    if (pop_size <= 0 || elite < 0 || elite >= pop_size ||
        ctx.lessons.empty() || ctx.rooms.empty() || ctx.teachers.empty()) {
        return empty_result;
    }
    if (generations < 0) generations = 0;

    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> idx_selector(0, pop_size - 1);

    // Инициализация популяции
    std::vector<Individual> pop(pop_size);
    std::vector<int> fits(pop_size);

    for (int i = 0; i < pop_size; ++i) {
        pop[i] = random_individual(ctx, rng);
        pop[i] = repair_conflicts(pop[i], ctx, rng);
        pop[i] = repair_group_buildings(pop[i], ctx, rng);
        fits[i] = evaluate(pop[i], ctx).score;
    }

    Individual best_ind = pop[0];
    int best_fit = fits[0];
    FitnessResult best_stats = evaluate(best_ind, ctx);

    for (int gen = 0; gen < generations; ++gen) {
        // Находим лучшего
        int best_idx = 0;
        for (int i = 1; i < pop_size; ++i) {
            if (fits[i] > fits[best_idx]) best_idx = i;
        }

        if (fits[best_idx] > best_fit) {
            best_fit = fits[best_idx];
            best_ind = pop[best_idx];
            best_stats = evaluate(best_ind, ctx);
        }

        if (verbose && gen % 20 == 0) {
            std::cout << "[gen " << gen << "] best=" << best_fit
                      << " | conf=" << best_stats.conflicts
                      << " cap=" << best_stats.capacity
                      << " PC=" << best_stats.computer
                      << " T_gap=" << best_stats.teacher_gaps
                      << " G_gap=" << best_stats.group_gaps
                      << " T_adj=" << best_stats.teacher_adj
                      << " G_adj=" << best_stats.group_adj << "\n";
        }

        // Элитизм
        std::vector<int> order(pop_size);
        std::iota(order.begin(), order.end(), 0);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return fits[a] > fits[b]; });

        std::vector<Individual> new_pop;
        std::vector<int> new_fits;
        new_pop.reserve(pop_size);
        new_fits.reserve(pop_size);

        for (int i = 0; i < elite && i < pop_size; ++i) {
            new_pop.push_back(pop[order[i]]);
            new_fits.push_back(fits[order[i]]);
        }

        // Скрещивание и мутация
        const int pairs_needed = (pop_size - elite + 1) / 2;
        for (int p = 0; p < pairs_needed; ++p) {
            const int idx1 = idx_selector(rng);
            const int idx2 = idx_selector(rng);

            Individual child1, child2;
            crossover(pop[idx1], pop[idx2], child1, child2, rng);

            mutate(child1, ctx, mutation_rate, rng);
            mutate(child2, ctx, mutation_rate, rng);

            child1 = repair_conflicts(child1, ctx, rng);
            child1 = repair_group_buildings(child1, ctx, rng);
            const int f1 = evaluate(child1, ctx).score;

            if (new_pop.size() < static_cast<size_t>(pop_size)) {
                new_pop.push_back(std::move(child1));
                new_fits.push_back(f1);
            }

            child2 = repair_conflicts(child2, ctx, rng);
            child2 = repair_group_buildings(child2, ctx, rng);
            const int f2 = evaluate(child2, ctx).score;

            if (new_pop.size() < static_cast<size_t>(pop_size)) {
                new_pop.push_back(std::move(child2));
                new_fits.push_back(f2);
            }
        }

        pop = std::move(new_pop);
        fits = std::move(new_fits);
    }

    // Финальная проверка
    const FitnessResult final_res = evaluate(best_ind, ctx);
    if (final_res.score > best_fit) {
        best_fit = final_res.score;
        best_stats = final_res;
    }

    return {std::move(best_ind), best_fit, best_stats};
}
