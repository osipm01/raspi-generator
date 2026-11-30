#pragma once

#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <unordered_map>
#include <algorithm>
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

inline std::string to_lower_utf8(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { out += static_cast<char>(std::tolower(c)); ++i; continue; }
        if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {          // 2-байтные: вся кириллица
            unsigned cp = ((c & 0x1F) << 6) | (s[i+1] & 0x3F);
            if (cp >= 0x0410 && cp <= 0x042F) cp += 0x20;      // А..Я -> а..я
            else if (cp == 0x0401) cp = 0x0451;                // Ё -> ё
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
            i += 2; continue;
        }
        out += s[i++];                                          // 3-байтные и т.д. — без изменений
    }
    return out;
}

class CSVImporter {
private:
    std::vector<std::vector<std::string>> read_csv_file(const std::string& filepath) {
        std::vector<std::vector<std::string>> rows;
        std::ifstream file(filepath);
        if (!file.is_open()) return rows;

        std::string line;
        while (std::getline(file, line)) {
            // Убираем BOM если есть (для UTF-8)
            if (rows.empty() && line.size() >= 3 &&
                (unsigned char)line[0] == 0xEF && (unsigned char)line[1] == 0xBB && (unsigned char)line[2] == 0xBF) {
                line = line.substr(3);
            }

            std::vector<std::string> cells;
            std::stringstream ss(line);
            std::string cell;
            while (std::getline(ss, cell, ',')) {
                if (cell.size() >= 2 && cell.front() == '"' && cell.back() == '"') {
                    cell = cell.substr(1, cell.size() - 2);
                }
                cells.push_back(cell);
            }
            rows.push_back(std::move(cells));
        }
        return rows;
    }

    int find_column(const std::vector<std::vector<std::string>>& rows, const std::vector<std::string>& aliases) {
        if (rows.empty()) return -1;
        for (size_t col = 0; col < rows[0].size(); ++col) {
            std::string header = data_parser::normalize(rows[0][col]);
            for (const auto& alias : aliases) {
                if (header == data_parser::normalize(alias)) return static_cast<int>(col);
            }
        }
        return -1;
    }

    std::string get_cell(const std::vector<std::vector<std::string>>& rows, int row, int col) {
        if (row < 0 || row >= static_cast<int>(rows.size())) return "";
        if (col < 0 || col >= static_cast<int>(rows[row].size())) return "";
        return rows[row][col];
    }

public:
    CSVImportResult import_from_directory(const std::string& dirpath) {
        CSVImportResult result;
        namespace fs = std::filesystem;

        if (!fs::exists(dirpath) || !fs::is_directory(dirpath)) {
            result.errors.push_back("Директория не найдена: " + dirpath);
            return result;
        }

        std::unordered_map<std::string, std::string> csv_files;
        for (const auto& entry : fs::directory_iterator(dirpath)) {
            if (entry.path().extension() == ".csv") {
                // C++20: используем u8string() для получения UTF-8
                // Для C++17 нужно конвертировать из wstring (см. ниже)
                std::string stem_utf8 = entry.path().stem().u8string();
                csv_files[data_parser::normalize(stem_utf8)] = entry.path().string();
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

private:
    void import_teachers(const std::string& filepath, CSVImportResult& result) {
        auto rows = read_csv_file(filepath);
        if (rows.size() < 2) return;

        int col_name = find_column(rows, {"преподаватель", "препод", "фио", "teacher"});
        int col_pref_building = find_column(rows, {"предпочитаемый корпус", "желаемый корпус"});
        int col_allowed = find_column(rows, {"разрешённые корпуса", "разрешенные корпуса"});
        int col_pref_time = find_column(rows, {"предпочитаемое время", "желаемое время"});

        if (col_name == -1) { result.errors.push_back("Преподаватели.csv: нет колонки \"Преподаватель\""); return; }

        for (size_t row = 1; row < rows.size(); ++row) {
            std::string name = get_cell(rows, row, col_name);
            if (name.empty()) continue;

            Teacher t;
            t.id = static_cast<int>(result.teachers.size());
            t.name = name;
            t.allowed_buildings = {0, 1, 2, 3, 4}; // По умолчанию

            if (col_allowed != -1) {
                std::string allowed = get_cell(rows, row, col_allowed);
                if (!allowed.empty()) {
                    t.allowed_buildings.clear();
                    auto parts = data_parser::split_string(allowed, ';');
                    if (parts.empty()) parts = data_parser::split_string(allowed, ',');
                    for (const auto& p : parts) {
                        // Индекс будет пересчитан позже, пока сохраняем как строку в name,
                        // но для простоты пока оставим заглушку, которую обработаем при финальной сборке
                    }
                }
            }
            if (col_pref_time != -1) {
                t.preferred_slots = data_parser::parse_preferred_slots(get_cell(rows, row, col_pref_time), result.errors, name);
            }
            result.teachers.push_back(std::move(t));
        }
    }

    void import_groups(const std::string& filepath, CSVImportResult& result) {
        auto rows = read_csv_file(filepath);
        if (rows.size() < 2) return;
        int col_name = find_column(rows, {"группа", "group"});
        int col_size = find_column(rows, {"размер", "численность", "студентов"});
        if (col_name == -1 || col_size == -1) { result.errors.push_back("Группы.csv: нет обязательных колонок"); return; }

        for (size_t row = 1; row < rows.size(); ++row) {
            std::string name = get_cell(rows, row, col_name);
            if (name.empty()) continue;
            int size = 0;
            try { size = std::stoi(get_cell(rows, row, col_size)); } catch (...) { continue; }
            if (size <= 0) continue;

            Group g; g.id = static_cast<int>(result.groups.size()); g.name = name; g.size = size;
            result.groups.push_back(std::move(g));
        }
    }

    void import_rooms(const std::string& filepath, CSVImportResult& result) {
        auto rows = read_csv_file(filepath);
        if (rows.size() < 2) return;
        int col_name = find_column(rows, {"аудитория", "room"});
        int col_building = find_column(rows, {"корпус", "building"});
        int col_capacity = find_column(rows, {"вместимость", "capacity"});
        int col_computer = find_column(rows, {"компьютерный класс", "компьютерный"});
        int col_ensemble = find_column(rows, {"ансамбль", "ensemble"});

        if (col_name == -1 || col_building == -1 || col_capacity == -1) { result.errors.push_back("Аудитории.csv: нет обязательных колонок"); return; }

        std::vector<std::string> building_names;
        std::unordered_map<std::string, int> building_index;
        for (size_t row = 1; row < rows.size(); ++row) {
            std::string b = get_cell(rows, row, col_building);
            if (!b.empty() && building_index.find(b) == building_index.end()) {
                building_index[b] = static_cast<int>(building_names.size());
                building_names.push_back(b);
            }
        }

        std::unordered_map<std::string, std::string> building_ensemble;
        for (size_t row = 1; row < rows.size(); ++row) {
            std::string b = get_cell(rows, row, col_building);
            std::string e = col_ensemble != -1 ? get_cell(rows, row, col_ensemble) : "";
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
            std::string name = get_cell(rows, row, col_name);
            std::string building = get_cell(rows, row, col_building);
            if (name.empty() || building.empty()) continue;

            int capacity = 0;
            try { capacity = std::stoi(get_cell(rows, row, col_capacity)); } catch (...) { continue; }
            if (capacity <= 0) continue;

            bool is_computer = col_computer != -1 && data_parser::parse_bool(get_cell(rows, row, col_computer));
            int b_idx = building_index[building];
            int ens_id = building_ensemble_id.count(b_idx) ? building_ensemble_id[b_idx] : b_idx;

            Room r;
            r.id = static_cast<int>(result.rooms.size());
            r.building = b_idx; r.capacity = capacity; r.is_computer = is_computer;
            r.name = name; r.building_name = building; r.ensemble = ens_id;
            result.rooms.push_back(std::move(r));
        }
    }

    void import_lessons(const std::string& filepath, CSVImportResult& result) {
        auto rows = read_csv_file(filepath);
        if (rows.size() < 2) return;
        int col_teacher = find_column(rows, {"преподаватель", "teacher"});
        int col_group = find_column(rows, {"группа", "group"});
        int col_kind = find_column(rows, {"тип", "kind"});
        int col_count = find_column(rows, {"пар в неделю", "количество пар"});
        int col_computer = find_column(rows, {"компьютерный класс"});
        int col_length = find_column(rows, {"длительность", "слотов"});
        int col_week = find_column(rows, {"неделя", "week"});

        if (col_teacher == -1 || col_group == -1) { result.errors.push_back("Нагрузка.csv: нет обязательных колонок"); return; }

        std::unordered_map<std::string, int> t_map, g_map;
        for (const auto& t : result.teachers) t_map[t.name] = t.id;
        for (const auto& g : result.groups) g_map[g.name] = g.id;

        for (size_t row = 1; row < rows.size(); ++row) {
            std::string t_name = get_cell(rows, row, col_teacher);
            std::string g_str = get_cell(rows, row, col_group);
            if (t_name.empty() || g_str.empty()) continue;

            auto g_names = data_parser::split_string(g_str, ',');
            if (g_names.empty()) continue;
            if (t_map.find(t_name) == t_map.end()) { result.errors.push_back("Преподаватель не найден: " + t_name); continue; }

            std::vector<int> g_ids;
            for (const auto& gn : g_names) {
                if (g_map.find(gn) != g_map.end()) g_ids.push_back(g_map[gn]);
            }
            if (g_ids.empty()) continue;

            ClassKind kind = col_kind != -1 ? data_parser::parse_kind(get_cell(rows, row, col_kind), g_ids.size()) : (g_ids.size() > 1 ? ClassKind::Lecture : ClassKind::Practice);
            int count = 1, length = 1;
            try { if (col_count != -1) count = std::stoi(get_cell(rows, row, col_count)); } catch (...) {}
            try { if (col_length != -1) length = std::stoi(get_cell(rows, row, col_length)); } catch (...) {}
            bool needs_pc = col_computer != -1 && data_parser::parse_bool(get_cell(rows, row, col_computer));
            Parity parity = col_week != -1 ? data_parser::parse_parity(get_cell(rows, row, col_week)) : Parity::Both;

            for (int i = 0; i < count; ++i) {
                Lesson l;
                l.id = static_cast<int>(result.lessons.size());
                l.teacher_id = t_map[t_name];
                l.group_id = g_ids[0];
                l.length = length; l.needs_computer = needs_pc; l.parity = parity; l.kind = kind;
                if (g_ids.size() > 1) l.extra_group_ids = std::vector<int>(g_ids.begin() + 1, g_ids.end());
                result.lessons.push_back(std::move(l));
            }
        }
    }
};

inline CSVImportResult import_from_csv_dir(const std::string& dirpath) {
    CSVImporter importer;
    return importer.import_from_directory(dirpath);
}
