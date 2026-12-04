#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include "models.h"
#include "constants.h"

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

CSVImportResult import_from_directory(const std::string& dirpath);
CSVImportResult import_from_csv_dir(const std::string& dirpath);

} // namespace csv_import
