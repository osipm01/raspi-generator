#pragma once

#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <unordered_map>
#include <algorithm>
#include <utility>
#include "models.h"
#include "constants.h"
#include "data_parser.h"

struct CSVImportResult {
    std::vector<Teacher> teachers;
    std::vector<Group> groups;
    std::vector<Room> rooms;
    std::vector<Lesson> lessons;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    bool success = false;
};

namespace csv_import {

// Корректная lowercase для ASCII-кириллицы (А-Я, Ё) в UTF-8.
// 3-байтные символы и выше не модифицируются — в текущем проекте они не используются.
inline std::string to_lower_utf8(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out += static_cast<char>(std::tolower(c));
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            unsigned cp = ((c & 0x1F) << 6) | (static_cast<unsigned char>(s[i+1]) & 0x3F);
            if (cp >= 0x0410 && cp <= 0x042F) cp += 0x20;
            else if (cp == 0x0401) cp = 0x0451;
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
            i += 2;
        } else {
            out += s[i++];
        }
    }
    return out;
}

inline std::vector<std::vector<std::string>> read_csv_file(const std::string& filepath) {
    std::vector<std::vector<std::string>> rows;
    std::ifstream file(filepath);
    if (!file.is_open()) return rows;

    std::string line;
    while (std::getline(file, line)) {
        if (rows.empty() && line.size() >= 3 &&
            static_cast<unsigned char>(line[0]) == 0xEF &&
            static_cast<unsigned char>(line[1]) == 0xBB &&
            static_cast<unsigned char>(line[2]) == 0xBF) {
            line = line.substr(3);
        }

        std::vector<std::string> cells;
        std::stringstream ss(line);
        std::string cell;
        while (std::getline(ss, cell, ',')) {
            if (cell.size() >= 2 && cell.front() == '"' && cell.back() == '"') {
                cell = cell.substr(1, cell.size() - 2);
            }
            cells.push_back(std::move(cell));
        }
        rows.push_back(std::move(cells));
    }
    return rows;
}

inline int find_column(const std::vector<std::vector<std::string>>& rows,
                       const std::vector<std::string>& aliases) {
    if (rows.empty()) return -1;
    for (size_t col = 0; col < rows[0].size(); ++col) {
        std::string header = data_parser::normalize(rows[0][col]);
        for (const auto& alias : aliases) {
            if (header == data_parser::normalize(alias)) return static_cast<int>(col);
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

inline void import_teachers(const std::string& filepath, CSVImportResult& result) {
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return;

    int header_column_name = find_column(rows, {"преподаватель", "препод", "фио", "teacher"});
    int header_column_pref_building = find_column(rows, {"предпочитаемый корпус", "желаемый корпус"});
    int header_column_allowed = find_column(rows, {"разрешённые корпуса", "разрешенные корпуса"});
    int header_column_pref_time = find_column(rows, {"предпочитаемое время", "желаемое время"});

    if (header_column_name == -1) {
        result.errors.push_back("Преподаватели.csv: нет колонки \"Преподаватель\"");
        return;
    }

    for (size_t row = 1; row < rows.size(); ++row) {
        std::string name = get_cell(rows, row, header_column_name);
        if (name.empty()) continue;

        Teacher t;
        t.id = static_cast<int>(result.teachers.size());
        t.name = std::move(name);
        t.allowed_buildings = {0, 1, 2, 3, 4};

        if (header_column_pref_time != -1) {
            auto [slots, errs] = data_parser::parse_preferred_slots(
                get_cell(rows, row, header_column_pref_time), t.name);
            t.preferred_slots = std::move(slots);
            result.errors.insert(result.errors.end(),
                                 std::make_move_iterator(errs.begin()),
                                 std::make_move_iterator(errs.end()));
        }
        result.teachers.push_back(std::move(t));
    }
}

inline void import_groups(const std::string& filepath, CSVImportResult& result) {
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return;

    int header_column_name = find_column(rows, {"группа", "group"});
    int header_column_size = find_column(rows, {"размер", "численность", "студентов"});
    if (header_column_name == -1 || header_column_size == -1) {
        result.errors.push_back("Группы.csv: нет обязательных колонок");
        return;
    }

    for (size_t row = 1; row < rows.size(); ++row) {
        std::string name = get_cell(rows, row, header_column_name);
        if (name.empty()) continue;
        int size = 0;
        try { size = std::stoi(get_cell(rows, row, header_column_size)); } catch (...) { continue; }
        if (size <= 0) continue;

        Group g;
        g.id = static_cast<int>(result.groups.size());
        g.name = std::move(name);
        g.size = size;
        result.groups.push_back(std::move(g));
    }
}

inline void import_rooms(const std::string& filepath, CSVImportResult& result) {
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return;

    int header_column_name = find_column(rows, {"аудитория", "room"});
    int header_column_building = find_column(rows, {"корпус", "building"});
    int header_column_capacity = find_column(rows, {"вместимость", "capacity"});
    int header_column_computer = find_column(rows, {"компьютерный класс", "компьютерный"});
    int header_column_ensemble = find_column(rows, {"ансамбль", "ensemble"});

    if (header_column_name == -1 || header_column_building == -1 || header_column_capacity == -1) {
        result.errors.push_back("Аудитории.csv: нет обязательных колонок");
        return;
    }

    std::vector<std::string> building_names;
    std::unordered_map<std::string, int> building_index;
    for (size_t row = 1; row < rows.size(); ++row) {
        std::string b = get_cell(rows, row, header_column_building);
        if (!b.empty() && building_index.find(b) == building_index.end()) {
            building_index[b] = static_cast<int>(building_names.size());
            building_names.push_back(std::move(b));
        }
    }

    std::unordered_map<std::string, std::string> building_ensemble;
    for (size_t row = 1; row < rows.size(); ++row) {
        std::string b = get_cell(rows, row, header_column_building);
        std::string e = header_column_ensemble != -1 ? get_cell(rows, row, header_column_ensemble) : "";
        if (!b.empty() && !e.empty()) building_ensemble[b] = e;
    }

    std::unordered_map<std::string, std::vector<int>> ensemble_members;
    for (const auto& [b, idx] : building_index) {
        std::string key = building_ensemble.count(b) ? building_ensemble[b] : b;
        ensemble_members[key].push_back(idx);
    }

    std::unordered_map<int, int> building_ensemble_id;
    for (const auto& [key, members] : ensemble_members) {
        int min_idx = *std::min_element(members.begin(), members.end());
        for (int idx : members) building_ensemble_id[idx] = min_idx;
    }

    for (size_t row = 1; row < rows.size(); ++row) {
        std::string name = get_cell(rows, row, header_column_name);
        std::string building = get_cell(rows, row, header_column_building);
        if (name.empty() || building.empty()) continue;

        int capacity = 0;
        try { capacity = std::stoi(get_cell(rows, row, header_column_capacity)); } catch (...) { continue; }
        if (capacity <= 0) continue;

        bool is_computer = header_column_computer != -1 &&
                           data_parser::parse_bool(get_cell(rows, row, header_column_computer));
        int b_idx = building_index[building];
        int ens_id = building_ensemble_id.count(b_idx) ? building_ensemble_id[b_idx] : b_idx;

        Room r;
        r.id = static_cast<int>(result.rooms.size());
        r.building = b_idx;
        r.capacity = capacity;
        r.is_computer = is_computer;
        r.name = std::move(name);
        r.building_name = std::move(building);
        r.ensemble = ens_id;
        result.rooms.push_back(std::move(r));
    }
}

inline void import_lessons(const std::string& filepath, CSVImportResult& result) {
    auto rows = read_csv_file(filepath);
    if (rows.size() < 2) return;

    int header_column_teacher = find_column(rows, {"преподаватель", "teacher"});
    int header_column_group = find_column(rows, {"группа", "group"});
    int header_column_kind = find_column(rows, {"тип", "kind"});
    int header_column_count = find_column(rows, {"пар в неделю", "количество пар"});
    int header_column_computer = find_column(rows, {"компьютерный класс"});
    int header_column_length = find_column(rows, {"длительность", "слотов"});
    int header_column_week = find_column(rows, {"неделя", "week"});

    if (header_column_teacher == -1 || header_column_group == -1) {
        result.errors.push_back("Нагрузка.csv: нет обязательных колонок");
        return;
    }

    std::unordered_map<std::string, int> t_map, g_map;
    for (const auto& t : result.teachers) t_map[t.name] = t.id;
    for (const auto& g : result.groups) g_map[g.name] = g.id;

    for (size_t row = 1; row < rows.size(); ++row) {
        std::string t_name = get_cell(rows, row, header_column_teacher);
        std::string g_str = get_cell(rows, row, header_column_group);
        if (t_name.empty() || g_str.empty()) continue;

        auto g_names = data_parser::split_string(g_str, ',');
        if (g_names.empty()) continue;
        if (t_map.find(t_name) == t_map.end()) {
            result.errors.push_back("Преподаватель не найден: " + t_name);
            continue;
        }

        std::vector<int> g_ids;
        for (const auto& gn : g_names) {
            if (g_map.find(gn) != g_map.end()) g_ids.push_back(g_map[gn]);
        }
        if (g_ids.empty()) continue;

        ClassKind kind = header_column_kind != -1 ?
            data_parser::parse_kind(get_cell(rows, row, header_column_kind), g_ids.size()) :
            (g_ids.size() > 1 ? ClassKind::Lecture : ClassKind::Practice);
        int count = 1, length = 1;
        try { if (header_column_count != -1) count = std::stoi(get_cell(rows, row, header_column_count)); } catch (...) {}
        try { if (header_column_length != -1) length = std::stoi(get_cell(rows, row, header_column_length)); } catch (...) {}
        bool needs_pc = header_column_computer != -1 &&
                        data_parser::parse_bool(get_cell(rows, row, header_column_computer));
        Parity parity = header_column_week != -1 ?
                        data_parser::parse_parity(get_cell(rows, row, header_column_week)) :
                        Parity::Both;

        for (int i = 0; i < count; ++i) {
            Lesson l;
            l.id = static_cast<int>(result.lessons.size());
            l.teacher_id = t_map[t_name];
            l.group_id = g_ids[0];
            l.length = length;
            l.needs_computer = needs_pc;
            l.parity = parity;
            l.kind = kind;
            if (g_ids.size() > 1) l.extra_group_ids = std::vector<int>(g_ids.begin() + 1, g_ids.end());
            result.lessons.push_back(std::move(l));
        }
    }
}

inline CSVImportResult import_from_directory(const std::string& dirpath) {
    CSVImportResult result;
    namespace fs = std::filesystem;

    if (!fs::exists(dirpath) || !fs::is_directory(dirpath)) {
        result.errors.push_back("Директория не найдена: " + dirpath);
        return result;
    }

    std::unordered_map<std::string, std::string> csv_files;
    for (const auto& entry : fs::directory_iterator(dirpath)) {
        if (entry.path().extension() == ".csv") {
            std::u8string u8s = entry.path().stem().u8string();
            std::string stem_utf8(u8s.begin(), u8s.end());
            csv_files[stem_utf8] = entry.path().string();
        }
    }

    if (csv_files.count("преподаватели")) import_teachers(csv_files["преподаватели"], result);
    else result.errors.push_back("Нет файла Преподаватели.csv");

    if (csv_files.count("группы")) import_groups(csv_files["группы"], result);
    else result.errors.push_back("Нет файла Группы.csv");

    if (csv_files.count("аудитории")) import_rooms(csv_files["аудитории"], result);
    else result.errors.push_back("Нет файла Аудитории.csv");

    if (csv_files.count("нагрузка")) import_lessons(csv_files["нагрузка"], result);
    else result.errors.push_back("Нет файла Нагрузка.csv");

    result.success = result.errors.empty();
    return result;
}

} // namespace csv_import

inline CSVImportResult import_from_csv_dir(const std::string& dirpath) {
    return csv_import::import_from_directory(dirpath);
}
