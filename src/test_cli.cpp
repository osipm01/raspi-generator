#include <iostream>
#include "../include/scheduler_ga.h"
#include "../include/csv_import.h"

int main(int argc, char* argv[]) {
    std::cout << "=== Консольный тест планировщика ===" << std::endl;

    // Если передан путь к папке с CSV, используем её
    if (argc > 1) {
        std::string dir = argv[1];
        std::cout << "Загрузка данных из: " << dir << std::endl;
        auto data = csv_import::import_from_csv_dir(dir);

        if (!data.success) {
            std::cerr << "Ошибка загрузки:" << std::endl;
            for (const auto& e : data.errors) std::cerr << " - " << e << std::endl;
            return 1;
        }

        SchedulerContext ctx(data.teachers, data.groups, data.rooms, data.lessons);
        auto res = run_ga(ctx, 60, 100, 4, 0.05, 42, true);

        std::cout << "Готово! Лучший скор: " << res.best_score
                  << ", Конфликтов: " << res.best_stats.conflicts << std::endl;
    }
    else {
        // Иначе генерируем синтетические данные
        std::cout << "Генерация тестовых данных..." << std::endl;
        auto data = generate_data(20, 15, 10, 0.1, 0.2, 0.3, 2, 42);

        SchedulerContext ctx(data.teachers, data.groups, data.rooms, data.lessons);
        auto res = run_ga(ctx, 40, 50, 4, 0.05, 42, true);

        std::cout << "Готово! Лучший скор: " << res.best_score
                  << ", Конфликтов: " << res.best_stats.conflicts << std::endl;
    }

    return 0;
}
