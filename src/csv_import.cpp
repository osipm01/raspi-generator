#include "csv_import.h"
#include "data_parser.h"

#include <fstream>
#include <sstream>
#include <filesystem>
#include <algorithm>
#include <utility>
#include <cctype>
#include <unordered_set>

namespace csv_import {

namespace {

// Разбивает строку по любому из разделителей ';' или ',' и обрезает пробелы.
inline std::vector<std::string> split_list(const std::string& s) {
    std::vector<std::string> result;
    std::string current;
    for (char c : s) {
        if (c == ';' || c == ',') {
            size_t start = current.find_first_not_of(" \t");
            size_t end = current.find_last_not_of(" \t");
            if (start != std::string::npos) {
                result.push_back(current.substr(start, end - start + 1));
            }
            current.clear();
        } else {
            current += c;
        }
    }
    size_t start = current.find_first_not_of(" \t");
    size_t end = current.find_last_not_of(" \t");
    if (start != std::string::npos) {
        result.push_back(current.substr(start, end - start + 1));
    }
    return result;
}

// Разбор строки CSV с поддержкой кавычек и экранирования "".
inline std::vector<std::string> parse_csv_line(const std::string& line) {
    std::vector<std::string> cells;
    std::string cell;
    bool in_quotes = false;

    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cell += '"';
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                cell += c;
            }
        } else if (c == '"') {
            in_quotes = true;
        } else if (c == ',') {
            cells.push_back(std::move(cell));
            cell.clear();
        } else {
            cell += c;
        }
    }
    cells.push_back(std::move(cell));
    return cells;
}

inline std::vector<std::vector<std::string>> read_csv_file(const std::string& filepath) {
    std::vector<std::vector<std::string>> rows;
    std::ifstream file(filepath);
    if (!file.is_open()) return rows;

    std::string line;
    while (std::getline(file, line)) {
        // CRLF: std::getline оставляет '\r' в конце строки.
        if (!line.empty() && line.back() == '\r') line.pop_back();

        if (rows.empty() && line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) {
            line = line.substr(3);
        }

        rows.push_back(parse_csv_line(line));
    }
    return rows;
}

inline int find_column(const std::vector<std::vector<std::string>>& rows,
                       const std::vector<std::string>& aliases) {
    if (rows.empty()) return -1;
    for (size_t col = 0; col < rows[0].size(); ++col) {
        const std::string header = data_parser::normalize_key(rows[0][col]);
        for (const auto& alias : aliases) {
            if (header == data_parser::normalize_key(alias)) return static_cast<int>(col);
        }
    }
    return -1;
}

inline std::string get_cell(const std::vector<std::vector<std::string>>& rows,
                            int row, int col) {
    if (row < 0 || row >= static_cast<int>(rows.size())) return "";
    if (col < 0 || col >= static_cast<int>(rows[row].size())) return "";
    return rows[row][col];
}

void import_teachers(const std::string& filepath, CSVImportResult& result,
                     const std::vector<std::string>& building_names) {
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return;

    const int header_column_name = find_column(rows, {"преподаватель", "препод", "фио", "teacher"});
    const int header_column_pref_building = find_column(rows, {"предпочитаемый корпус", "желаемый корпус"});
    const int header_column_allowed = find_column(rows, {"разрешённые корпуса", "разрешенные корпуса"});
    const int header_column_pref_time = find_column(rows, {"предпочитаемое время", "желаемое время"});

    if (header_column_name == -1) {
        result.errors.push_back("Преподаватели.csv: нет колонки \"Преподаватель\"");
        return;
    }

    // Ключ — нормализованное имя корпуса, значение — индекс в building_names.
    std::unordered_map<std::string, int> building_lookup;
    for (size_t i = 0; i < building_names.size(); ++i) {
        building_lookup[data_parser::normalize_key(building_names[i])] = static_cast<int>(i);
    }

    for (size_t row = 1; row < rows.size(); ++row) {
        std::string name = get_cell(rows, row, header_column_name);
        if (name.empty()) continue;

        Teacher t;
        t.id = static_cast<int>(result.teachers.size());
        t.name = std::move(name);
        // Пустое множество означает «разрешены все корпуса».
        t.allowed_buildings.clear();

        if (header_column_pref_time != -1) {
            auto [slots, errs] = data_parser::parse_preferred_slots(
                get_cell(rows, row, header_column_pref_time), t.name);
            t.preferred_slots = std::move(slots);
            // Ошибка формата предпочтений — предупреждение, а не отказ импорта.
            for (auto& err : errs) result.warnings.push_back(std::move(err));
        }

        if (header_column_pref_building != -1 && !building_lookup.empty()) {
            const std::string cell = get_cell(rows, row, header_column_pref_building);
            const auto parts = split_list(cell);
            if (!parts.empty()) {
                auto it = building_lookup.find(data_parser::normalize_key(parts[0]));
                if (it != building_lookup.end()) {
                    t.preferred_building = it->second;
                } else {
                    result.warnings.push_back(
                        "Преподаватели.csv: " + t.name +
                        " — неизвестный предпочитаемый корпус \"" + parts[0] + "\"");
                }
            }
        }

        if (header_column_allowed != -1 && !building_lookup.empty()) {
            const std::string cell = get_cell(rows, row, header_column_allowed);
            const auto parts = split_list(cell);
            if (!parts.empty()) {
                std::unordered_set<int> allowed;
                for (const auto& part : parts) {
                    auto it = building_lookup.find(data_parser::normalize_key(part));
                    if (it != building_lookup.end()) {
                        allowed.insert(it->second);
                    } else {
                        result.warnings.push_back(
                            "Преподаватели.csv: " + t.name +
                            " — неизвестный корпус \"" + part + "\"");
                    }
                }
                if (!allowed.empty()) t.allowed_buildings = std::move(allowed);
            }
        }

        result.teachers.push_back(std::move(t));
    }
}

void import_groups(const std::string& filepath, CSVImportResult& result) {
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return;

    const int header_column_name = find_column(rows, {"группа", "group"});
    const int header_column_size = find_column(rows, {"размер", "численность", "студентов"});
    if (header_column_name == -1 || header_column_size == -1) {
        result.errors.push_back("Группы.csv: нет обязательных колонок");
        return;
    }

    for (size_t row = 1; row < rows.size(); ++row) {
        std::string name = get_cell(rows, row, header_column_name);
        if (name.empty()) continue;

        int size = 0;
        try {
            size = std::stoi(get_cell(rows, row, header_column_size));
        } catch (const std::exception&) {
            result.warnings.push_back(
                "Группы.csv: " + name + " — размер не является числом");
            continue;
        }
        if (size <= 0) {
            result.warnings.push_back(
                "Группы.csv: " + name + " — размер должен быть больше нуля");
            continue;
        }

        Group g;
        g.id = static_cast<int>(result.groups.size());
        g.name = std::move(name);
        g.size = size;
        result.groups.push_back(std::move(g));
    }
}

// Возвращает имена корпусов в порядке присвоенных индексов.
std::vector<std::string> import_rooms(const std::string& filepath, CSVImportResult& result) {
    std::vector<std::string> building_names;
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return building_names;

    const int header_column_name = find_column(rows, {"аудитория", "room"});
    const int header_column_building = find_column(rows, {"корпус", "building"});
    const int header_column_capacity = find_column(rows, {"вместимость", "capacity"});
    const int header_column_computer = find_column(rows, {"компьютерный класс", "компьютерный"});
    const int header_column_ensemble = find_column(rows, {"ансамбль", "ensemble"});

    if (header_column_name == -1 || header_column_building == -1 || header_column_capacity == -1) {
        result.errors.push_back("Аудитории.csv: нет обязательных колонок");
        return building_names;
    }

    std::unordered_map<std::string, int> building_index;
    for (size_t row = 1; row < rows.size(); ++row) {
        const std::string building = get_cell(rows, row, header_column_building);
        if (building.empty()) continue;
        const std::string key = data_parser::normalize_key(building);
        if (building_index.find(key) == building_index.end()) {
            building_index[key] = static_cast<int>(building_names.size());
            building_names.push_back(building);
        }
    }

    // Явное имя ансамбля для корпуса (если колонка есть).
    std::unordered_map<std::string, std::string> building_ensemble;
    for (size_t row = 1; row < rows.size(); ++row) {
        const std::string building = get_cell(rows, row, header_column_building);
        const std::string ensemble = header_column_ensemble != -1
            ? get_cell(rows, row, header_column_ensemble)
            : "";
        if (!building.empty() && !ensemble.empty()) {
            building_ensemble[data_parser::normalize_key(building)] =
                data_parser::normalize_key(ensemble);
        }
    }

    // Корпуса, объединённые в один ансамбль, получают общий идентификатор.
    std::unordered_map<std::string, std::vector<int>> ensemble_members;
    for (const auto& [key, index] : building_index) {
        auto it = building_ensemble.find(key);
        const std::string ensemble_key = it != building_ensemble.end() ? it->second : key;
        ensemble_members[ensemble_key].push_back(index);
    }

    std::unordered_map<int, int> building_ensemble_id;
    for (const auto& [ensemble_key, members] : ensemble_members) {
        const int min_index = *std::min_element(members.begin(), members.end());
        for (int index : members) building_ensemble_id[index] = min_index;
    }

    for (size_t row = 1; row < rows.size(); ++row) {
        std::string name = get_cell(rows, row, header_column_name);
        const std::string building = get_cell(rows, row, header_column_building);
        if (name.empty() || building.empty()) continue;

        int capacity = 0;
        try {
            capacity = std::stoi(get_cell(rows, row, header_column_capacity));
        } catch (const std::exception&) {
            result.warnings.push_back(
                "Аудитории.csv: " + name + " — вместимость не является числом");
            continue;
        }
        if (capacity <= 0) {
            result.warnings.push_back(
                "Аудитории.csv: " + name + " — вместимость должна быть больше нуля");
            continue;
        }

        const bool is_computer = header_column_computer != -1 &&
                                 data_parser::parse_bool(get_cell(rows, row, header_column_computer));
        const int building_idx = building_index[data_parser::normalize_key(building)];
        const int ensemble_id = building_ensemble_id.count(building_idx)
            ? building_ensemble_id[building_idx]
            : building_idx;

        Room r;
        r.id = static_cast<int>(result.rooms.size());
        r.building = building_idx;
        r.capacity = capacity;
        r.is_computer = is_computer;
        r.name = std::move(name);
        r.building_name = building;
        r.ensemble = ensemble_id;
        result.rooms.push_back(std::move(r));
    }

    return building_names;
}

void import_lessons(const std::string& filepath, CSVImportResult& result) {
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return;

    const int header_column_teacher = find_column(rows, {"преподаватель", "teacher"});
    const int header_column_group = find_column(rows, {"группа", "group"});
    const int header_column_kind = find_column(rows, {"тип", "kind"});
    const int header_column_count = find_column(rows, {"пар в неделю", "количество пар"});
    const int header_column_computer = find_column(rows, {"компьютерный класс"});
    const int header_column_length = find_column(rows, {"длительность", "слотов"});
    const int header_column_week = find_column(rows, {"неделя", "week"});

    if (header_column_teacher == -1 || header_column_group == -1) {
        result.errors.push_back("Нагрузка.csv: нет обязательных колонок");
        return;
    }

    std::unordered_map<std::string, int> teacher_id_by_name;
    std::unordered_map<std::string, int> group_id_by_name;
    for (const auto& t : result.teachers) {
        teacher_id_by_name[data_parser::normalize_key(t.name)] = t.id;
    }
    for (const auto& g : result.groups) {
        group_id_by_name[data_parser::normalize_key(g.name)] = g.id;
    }

    for (size_t row = 1; row < rows.size(); ++row) {
        const std::string teacher_name = get_cell(rows, row, header_column_teacher);
        const std::string group_cell = get_cell(rows, row, header_column_group);
        if (teacher_name.empty() || group_cell.empty()) continue;

        const auto group_names = data_parser::split_string(group_cell, ',');
        if (group_names.empty()) continue;

        auto teacher_it = teacher_id_by_name.find(data_parser::normalize_key(teacher_name));
        if (teacher_it == teacher_id_by_name.end()) {
            result.errors.push_back("Преподаватель не найден: " + teacher_name);
            continue;
        }

        std::vector<int> group_ids;
        for (const auto& group_name : group_names) {
            auto it = group_id_by_name.find(data_parser::normalize_key(group_name));
            if (it != group_id_by_name.end()) {
                group_ids.push_back(it->second);
            } else {
                result.warnings.push_back("Нагрузка.csv: группа не найдена: " + group_name);
            }
        }
        if (group_ids.empty()) continue;

        const ClassKind kind = header_column_kind != -1
            ? data_parser::parse_kind(get_cell(rows, row, header_column_kind), group_ids.size())
            : (group_ids.size() > 1 ? ClassKind::Lecture : ClassKind::Practice);

        int count = 1;
        int length = 1;
        if (header_column_count != -1) {
            try {
                count = std::stoi(get_cell(rows, row, header_column_count));
            } catch (const std::exception&) {
                result.warnings.push_back(
                    "Нагрузка.csv: " + teacher_name + " — количество пар не является числом");
            }
        }
        if (header_column_length != -1) {
            try {
                length = std::stoi(get_cell(rows, row, header_column_length));
            } catch (const std::exception&) {
                result.warnings.push_back(
                    "Нагрузка.csv: " + teacher_name + " — длительность не является числом");
            }
        }

        if (count < 1) {
            result.warnings.push_back(
                "Нагрузка.csv: " + teacher_name + " — количество пар должно быть больше нуля");
            continue;
        }
        if (length < 1 || length > SLOTS_PER_DAY) {
            result.warnings.push_back(
                "Нагрузка.csv: " + teacher_name + " — длительность должна быть 1.." +
                std::to_string(SLOTS_PER_DAY));
            continue;
        }

        const bool needs_pc = header_column_computer != -1 &&
                              data_parser::parse_bool(get_cell(rows, row, header_column_computer));
        const Parity parity = header_column_week != -1
            ? data_parser::parse_parity(get_cell(rows, row, header_column_week))
            : Parity::Both;

        for (int i = 0; i < count; ++i) {
            Lesson l;
            l.id = static_cast<int>(result.lessons.size());
            l.teacher_id = teacher_it->second;
            l.group_id = group_ids[0];
            l.length = length;
            l.needs_computer = needs_pc;
            l.parity = parity;
            l.kind = kind;
            if (group_ids.size() > 1) {
                l.extra_group_ids.assign(group_ids.begin() + 1, group_ids.end());
            }
            l.rebuild_group_ids();
            result.lessons.push_back(std::move(l));
        }
    }
}

} // namespace

CSVImportResult import_from_directory(const std::string& dirpath) {
    CSVImportResult result;
    namespace fs = std::filesystem;

    if (!fs::exists(dirpath) || !fs::is_directory(dirpath)) {
        result.errors.push_back("Директория не найдена: " + dirpath);
        return result;
    }

    // Ключи файлов — UTF-8 lowercase, чтобы совпадали с поиском ниже.
    std::unordered_map<std::string, std::string> csv_files;
    for (const auto& entry : fs::directory_iterator(dirpath)) {
        if (entry.path().extension() == ".csv") {
            const std::u8string u8s = entry.path().stem().u8string();
            const std::string stem_utf8(u8s.begin(), u8s.end());
            csv_files[data_parser::lower_utf8(stem_utf8)] = entry.path().string();
        }
    }

    // Порядок важен: аудитории нужны, чтобы разобрать корпуса преподавателей,
    // а преподаватели и группы — чтобы разобрать нагрузку.
    std::vector<std::string> building_names;
    if (csv_files.count("аудитории")) {
        building_names = import_rooms(csv_files["аудитории"], result);
    } else {
        result.errors.push_back("Нет файла Аудитории.csv");
    }

    if (csv_files.count("преподаватели")) {
        import_teachers(csv_files["преподаватели"], result, building_names);
    } else {
        result.errors.push_back("Нет файла Преподаватели.csv");
    }

    if (csv_files.count("группы")) {
        import_groups(csv_files["группы"], result);
    } else {
        result.errors.push_back("Нет файла Группы.csv");
    }

    if (csv_files.count("нагрузка")) {
        import_lessons(csv_files["нагрузка"], result);
    } else {
        result.errors.push_back("Нет файла Нагрузка.csv");
    }

    result.success = result.errors.empty();
    return result;
}

CSVImportResult import_from_csv_dir(const std::string& dirpath) {
    return import_from_directory(dirpath);
}

} // namespace csv_import
