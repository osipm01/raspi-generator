#include "../include/scheduler_ga.h"
#include "../include/csv_import.h"
#include <vector>

// Эта библиотека может использоваться как DLL для других приложений
// или как статическая библиотека для GUI

// Структура для возврата результата (должна совпадать с той, что в gui_main.cpp)
struct ScheduleResult {
    int* data;
    int length;
    int best_score;
    int conflicts;
};

extern "C" {

// Функция запуска планировщика на основе данных из CSV-директории
ScheduleResult* run_scheduler_from_csv(const char* dirpath,
                                       int pop_size, int generations,
                                       unsigned int seed) {
    // Вызываем правильную функцию из csv_import.h
    auto data = csv_import::import_from_csv_dir(std::string(dirpath));

    if (!data.success) {
        return nullptr;
    }

    SchedulerContext ctx(data.teachers, data.groups, data.rooms, data.lessons);
    auto ga_res = run_ga(ctx, pop_size, generations, 4, 0.05, seed, false);

    auto* result = new ScheduleResult();
    result->length = static_cast<int>(ga_res.best_individual.size() * 2);
    result->data = new int[result->length];
    result->best_score = ga_res.best_score;
    result->conflicts = ga_res.best_stats.conflicts;

    for (size_t i = 0; i < ga_res.best_individual.size(); ++i) {
        result->data[i * 2] = ga_res.best_individual[i].slot;
        result->data[i * 2 + 1] = ga_res.best_individual[i].room_id;
    }

    return result;
}

// Функция освобождения памяти
void free_schedule_result(ScheduleResult* res) {
    if (res) {
        delete[] res->data;
        delete res;
    }
}

} // extern "C"
