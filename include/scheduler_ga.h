#pragma once

#include "scheduler_fitness.h"
#include <thread>
#include <mutex>
#include <iostream>

// ==========================================================
// ВСПОМОГАТЕЛЬНЫЕ ФУНКЦИИ ДЛЯ REPAIR
// ==========================================================

// Проверка, свободен ли слот для занятия
inline bool is_slot_free(const SchedulerContext& ctx, const Individual& ind,
                         int lesson_idx, int new_slot, int new_room_id,
                         const std::vector<int>& t_busy, const std::vector<int>& g_busy, const std::vector<int>& r_busy) {
    const auto& lesson = ctx.lessons[lesson_idx];
    if (slot_time(ctx, new_slot) + lesson.length > SLOTS_PER_DAY) return false;

    for (int w : lesson.weeks()) {
        for (int s = new_slot; s < new_slot + lesson.length; ++s) {
            int time_idx = w * TOTAL_SLOTS + s;
            if (t_busy[time_idx] != -1 && t_busy[time_idx] != lesson.id) return false;

            for (int gid : lesson.group_ids()) {
                // Упрощение: g_busy хранит lesson_id. Если там чужой lesson_id - конфликт.
            }
        }
    }
    return true;
}

// ==========================================================
// REPAIR ОПЕРАТОРЫ
// ==========================================================

// 1. Исправление ансамблей групп (не более 1 смены ансамбля в день)
inline Individual repair_group_buildings(Individual ind, const SchedulerContext& ctx, std::mt19937& rng) {
    std::uniform_int_distribution<int> dist_room(0, 1000);

    int time_slots = 2 * TOTAL_SLOTS;
    std::vector<std::vector<bool>> room_busy(ctx.rooms.size(), std::vector<bool>(time_slots, false));

    for (size_t i = 0; i < ctx.lessons.size(); ++i) {
        int slot = ind[i].slot;
        int room_id = ind[i].room_id;
        const auto& lesson = ctx.lessons[i];
        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                room_busy[room_id][w * TOTAL_SLOTS + s] = true;
            }
        }
    }

    // Группируем индексы занятий по (group_id, week, day)
    std::unordered_map<int, std::vector<int>> group_day_lessons;
    for (size_t i = 0; i < ctx.lessons.size(); ++i) {
        int slot = ind[i].slot;
        int d = slot_day(ctx, slot);
        const auto& lesson = ctx.lessons[i];
        for (int w : lesson.weeks()) {
            for (int gid : lesson.group_ids()) {
                int key = (gid << 16) | (w << 8) | d;
                group_day_lessons[key].push_back(i);
            }
        }
    }

    for (auto& [key, idxs] : group_day_lessons) {
        if (idxs.size() <= 1) continue;

        // Считаем частоту ансамблей
        std::unordered_map<int, int> ens_count;
        for (int i : idxs) {
            int room_id = ind[i].room_id;
            ens_count[ctx.rooms[room_id].ensemble]++;
        }

        // Сортируем ансамбли по убыванию частоты
        std::vector<std::pair<int, int>> sorted_ens(ens_count.begin(), ens_count.end());
        std::sort(sorted_ens.begin(), sorted_ens.end(), [](const auto& a, const auto& b) {
            return a.second > b.second;
        });

        int main_ens = -1;
        for (const auto& [ens, count] : sorted_ens) {
            bool ok = true;
            for (int i : idxs) {
                const auto& lesson = ctx.lessons[i];
                int size = ctx.lesson_sizes[i];
                bool found = false;
                for (int r_id : ctx.rooms_by_ensemble[ens]) {
                    const auto& room = ctx.rooms[r_id];
                    if (room.capacity >= size && room.is_computer == lesson.needs_computer) {
                        found = true;
                        break;
                    }
                }
                if (!found) {
                    for (int r_id : ctx.rooms_by_ensemble[ens]) {
                        if (ctx.rooms[r_id].capacity >= size) {
                            found = true;
                            break;
                        }
                    }
                }
                if (!found) { ok = false; break; }
            }
            if (ok) {
                main_ens = ens;
                break;
            }
        }

        if (main_ens == -1) continue;

        // Переносим занятия в главный ансамбль
        for (int i : idxs) {
            int slot = ind[i].slot;
            int old_room_id = ind[i].room_id;
            if (ctx.rooms[old_room_id].ensemble != main_ens) {
                const auto& lesson = ctx.lessons[i];
                int size = ctx.lesson_sizes[i];

                std::vector<int> candidates;
                for (int r_id : ctx.rooms_by_ensemble[main_ens]) {
                    const auto& room = ctx.rooms[r_id];
                    if (room.capacity >= size && room.is_computer == lesson.needs_computer) {
                        bool free = true;
                        for (int w : lesson.weeks()) {
                            for (int s = slot; s < slot + lesson.length; ++s) {
                                if (room_busy[r_id][w * TOTAL_SLOTS + s]) {
                                    free = false;
                                    break;
                                }
                            }
                            if (!free) break;
                        }
                        if (free) candidates.push_back(r_id);
                    }
                }

                if (!candidates.empty()) {
                    std::uniform_int_distribution<size_t> dist(0, candidates.size() - 1);
                    int new_room_id = candidates[dist(rng)];

                    for (int w : lesson.weeks()) {
                        for (int s = slot; s < slot + lesson.length; ++s) {
                            room_busy[old_room_id][w * TOTAL_SLOTS + s] = false;
                            room_busy[new_room_id][w * TOTAL_SLOTS + s] = true;
                        }
                    }
                    ind[i].room_id = new_room_id;
                }
            }
        }
    }
    return ind;
}

// 2. Исправление конфликтов (жадный алгоритм)
inline Individual repair_conflicts(Individual ind, const SchedulerContext& ctx, std::mt19937& rng) {
    int time_slots = 2 * TOTAL_SLOTS;

    std::vector<std::vector<int>> teacher_busy(ctx.teachers.size(), std::vector<int>(time_slots, -1));
    std::vector<std::vector<int>> group_busy(ctx.groups.size(), std::vector<int>(time_slots, -1));
    std::vector<std::vector<int>> room_busy(ctx.rooms.size(), std::vector<int>(time_slots, -1));

    for (size_t i = 0; i < ctx.lessons.size(); ++i) {
        int slot = ind[i].slot;
        int room_id = ind[i].room_id;
        const auto& lesson = ctx.lessons[i];
        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                int t_idx = w * TOTAL_SLOTS + s;
                teacher_busy[lesson.teacher_id][t_idx] = lesson.id;
                for (int gid : lesson.group_ids()) {
                    group_busy[gid][t_idx] = lesson.id;
                }
                room_busy[room_id][t_idx] = lesson.id;
            }
        }
    }

    auto is_free = [&](int lesson_idx, int slot, int room_id) {
        const auto& lesson = ctx.lessons[lesson_idx];
        if (slot_time(ctx, slot) + lesson.length > SLOTS_PER_DAY) return false;
        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                int t_idx = w * TOTAL_SLOTS + s;
                if (teacher_busy[lesson.teacher_id][t_idx] != -1 && teacher_busy[lesson.teacher_id][t_idx] != lesson.id) return false;
                for (int gid : lesson.group_ids()) {
                    if (group_busy[gid][t_idx] != -1 && group_busy[gid][t_idx] != lesson.id) return false;
                }
                if (room_busy[room_id][t_idx] != -1 && room_busy[room_id][t_idx] != lesson.id) return false;
            }
        }
        return true;
    };

    auto place = [&](int lesson_idx, int slot, int room_id) {
        const auto& lesson = ctx.lessons[lesson_idx];
        int old_room = ind[lesson_idx].room_id;
        int old_slot = ind[lesson_idx].slot;

        for (int w : lesson.weeks()) {
            for (int s = old_slot; s < old_slot + lesson.length; ++s) {
                int t_idx = w * TOTAL_SLOTS + s;
                if (teacher_busy[lesson.teacher_id][t_idx] == lesson.id) teacher_busy[lesson.teacher_id][t_idx] = -1;
                for (int gid : lesson.group_ids()) {
                    if (group_busy[gid][t_idx] == lesson.id) group_busy[gid][t_idx] = -1;
                }
                if (room_busy[old_room][t_idx] == lesson.id) room_busy[old_room][t_idx] = -1;
            }
        }

        ind[lesson_idx] = {slot, room_id};
        for (int w : lesson.weeks()) {
            for (int s = slot; s < slot + lesson.length; ++s) {
                int t_idx = w * TOTAL_SLOTS + s;
                teacher_busy[lesson.teacher_id][t_idx] = lesson.id;
                for (int gid : lesson.group_ids()) {
                    group_busy[gid][t_idx] = lesson.id;
                }
                room_busy[room_id][t_idx] = lesson.id;
            }
        }
    };

    std::vector<int> order(ctx.lessons.size());
    std::iota(order.begin(), order.end(), 0);
    std::shuffle(order.begin(), order.end(), rng);

    for (int i : order) {
        int slot = ind[i].slot;
        int room_id = ind[i].room_id;
        const auto& lesson = ctx.lessons[i];

        if (is_free(i, slot, room_id)) continue;

        bool placed = false;

        for (int cand_room : ctx.suitable_rooms[i]) {
            if (is_free(i, slot, cand_room)) {
                place(i, slot, cand_room);
                placed = true;
                break;
            }
        }
        if (placed) continue;

        std::vector<int> slots(TOTAL_SLOTS);
        std::iota(slots.begin(), slots.end(), 0);
        std::shuffle(slots.begin(), slots.end(), rng);

        for (int new_slot : slots) {
            for (int cand_room : ctx.suitable_rooms[i]) {
                if (is_free(i, new_slot, cand_room)) {
                    place(i, new_slot, cand_room);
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
    Individual ind(ctx.lessons.size());
    std::uniform_int_distribution<int> dist_slot(0, TOTAL_SLOTS - 1);

    for (size_t i = 0; i < ctx.lessons.size(); ++i) {
        int slot = dist_slot(rng);
        const auto& suitable = ctx.suitable_rooms[i];
        if (suitable.empty()) {
            // Нет подходящих аудиторий — ставим любую (будет штраф capacity)
            ind[i] = {slot, 0};
        } else {
            std::uniform_int_distribution<size_t> dist_room(0, suitable.size() - 1);
            ind[i] = {slot, suitable[dist_room(rng)]};
        }
    }
    return ind;
}

inline void crossover(const Individual& p1, const Individual& p2, Individual& c1, Individual& c2, std::mt19937& rng) {
    size_t n = p1.size();
    if (n < 2) {
        c1 = p1;
        c2 = p2;
        return;
    }
    std::uniform_int_distribution<size_t> dist(1, n - 1);
    size_t point = dist(rng);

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

    for (size_t i = 0; i < ind.size(); ++i) {
        if (dist_prob(rng) < rate) {
            std::uniform_real_distribution<double> coin(0.0, 1.0);
            if (coin(rng) < 0.6) {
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
}

// ==========================================================
// ОСНОВНОЙ ЦИКЛ ГА
// ==========================================================

struct GAResult {
    Individual best_individual;
    int best_score;
    FitnessResult best_stats;
};

inline GAResult run_ga(const SchedulerContext& ctx,
                       int pop_size = 60, int generations = 300, int elite = 4,
                       double mutation_rate = 0.05, unsigned int seed = 1, bool verbose = true) {

    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> idx_selector(0, pop_size - 1);

    // Инициализация популяции
    std::vector<Individual> pop(pop_size);
    std::vector<int> fits(pop_size);

    for (int i = 0; i < pop_size; ++i) {
        pop[i] = random_individual(ctx, rng);
        pop[i] = repair_conflicts(pop[i], ctx, rng);
        pop[i] = repair_group_buildings(pop[i], ctx, rng);
        auto res = evaluate(pop[i], ctx);
        fits[i] = res.score;
    }

    Individual best_ind = pop[0];
    int best_fit = fits[0];
    FitnessResult best_stats;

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
                      << " G_gap=" << best_stats.group_gaps << "\n";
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
        int pairs_needed = (pop_size - elite + 1) / 2;
        for (int p = 0; p < pairs_needed; ++p) {
            int idx1 = idx_selector(rng);
            int idx2 = idx_selector(rng);

            Individual child1, child2;
            crossover(pop[idx1], pop[idx2], child1, child2, rng);

            mutate(child1, ctx, mutation_rate, rng);
            mutate(child2, ctx, mutation_rate, rng);

            child1 = repair_conflicts(child1, ctx, rng);
            child1 = repair_group_buildings(child1, ctx, rng);
            int f1 = evaluate(child1, ctx).score;

            if (new_pop.size() < static_cast<size_t>(pop_size)) {
                new_pop.push_back(std::move(child1));
                new_fits.push_back(f1);
            }

            child2 = repair_conflicts(child2, ctx, rng);
            child2 = repair_group_buildings(child2, ctx, rng);
            int f2 = evaluate(child2, ctx).score;

            if (new_pop.size() < static_cast<size_t>(pop_size)) {
                new_pop.push_back(std::move(child2));
                new_fits.push_back(f2);
            }
        }

        pop = std::move(new_pop);
        fits = std::move(new_fits);
    }

    // Финальная проверка
    auto final_res = evaluate(best_ind, ctx);
    if (final_res.score > best_fit) {
        best_fit = final_res.score;
        best_stats = final_res;
    }

    return {best_ind, best_fit, best_stats};
}
