#pragma once

#include <string>
#include <string_view>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <regex>
#include <algorithm>
#include <sstream>
#include <cctype>
#include <utility>
#include "constants.h"

namespace data_parser {

// Приведение к нижнему регистру с корректной обработкой UTF-8 кириллицы.
// std::tolower по байтам не меняет регистр символов вне ASCII.
inline std::string lower_utf8(std::string_view s) {
    std::string result;
    result.reserve(s.size());
    const int n = static_cast<int>(s.size());
    for (int i = 0; i < n; ) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            result += static_cast<char>(std::tolower(c));
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < n) {
            unsigned int cp = ((c & 0x1F) << 6) |
                              (static_cast<unsigned char>(s[i + 1]) & 0x3F);
            if (cp >= 0x0410 && cp <= 0x042F) cp += 0x20;        // А-Я -> а-я
            else if (cp == 0x0401) cp = 0x0451;                  // Ё -> ё
            result += static_cast<char>(0xC0 | (cp >> 6));
            result += static_cast<char>(0x80 | (cp & 0x3F));
            i += 2;
        } else {
            result += s[i++];
        }
    }
    return result;
}

// Нормализация строки: lowercase, замена ё на е, сжатие пробелов
inline std::string normalize(std::string_view s) {
    std::string result(s);

    size_t pos = 0;
    while ((pos = result.find("ё", pos)) != std::string::npos) {
        result.replace(pos, 2, "е");
        pos += 2;
    }

    for (char& c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }

    std::string compressed;
    compressed.reserve(result.size());
    bool last_was_space = true;
    for (char c : result) {
        if (std::isspace(static_cast<unsigned char>(c))) {
            if (!last_was_space) {
                compressed += ' ';
                last_was_space = true;
            }
        } else {
            compressed += c;
            last_was_space = false;
        }
    }
    if (!compressed.empty() && compressed.back() == ' ') {
        compressed.pop_back();
    }
    return compressed;
}

// Ключ для сравнения пользовательских строк: UTF-8 lowercase + normalize.
inline std::string normalize_key(std::string_view s) {
    return normalize(lower_utf8(s));
}

// Парсинг предпочтений времени: "Пн 1, Ср 3-4, Пт 2:5" -> {slot: weight}
inline std::pair<std::unordered_map<int, int>, std::vector<std::string>> parse_preferred_slots(
    const std::string& text, const std::string& where) {

    std::unordered_map<int, int> result;
    std::vector<std::string> errors;

    std::unordered_map<std::string, int> days;
    for (size_t i = 0; i < DAYS; ++i) {
        days[normalize(DAY_NAMES[i])] = static_cast<int>(i);
    }

    // Кэшированные регулярки — компилируются один раз.
    // Разделитель диапазона — дефис или пробел, вес — через двоеточие.
    static std::regex part_re(R"([;,])");
    static std::regex slot_re(
        R"(([^\d\s]+)\s*(\d{1,2})(?:(?:\s*[-–—]\s*|\s+)(\d{1,2}))?(?:\s*:\s*(\d{1,2}))?)");

    std::sregex_token_iterator iter(text.begin(), text.end(), part_re, -1);
    std::sregex_token_iterator end;

    for (; iter != end; ++iter) {
        std::string part = normalize(iter->str());
        if (part.empty()) continue;

        std::smatch match;

        if (std::regex_match(part, match, slot_re)) {
            std::string day_name = normalize(match[1].str());
            if (days.find(day_name) == days.end()) {
                errors.push_back(where + ": не удалось разобрать \"" + part + "\"");
                continue;
            }

            int d = days[day_name];
            int a = 0;
            int b = 0;
            int w = 0;
            try {
                a = std::stoi(match[2].str());
                b = match[3].matched ? std::stoi(match[3].str()) : a;
                w = match[4].matched ? std::stoi(match[4].str()) : 4;
            } catch (const std::exception&) {
                errors.push_back(where + ": \"" + part + "\" — число вне диапазона");
                continue;
            }

            if (a < 1 || b > SLOTS_PER_DAY || a > b || w < 1 || w > 5) {
                errors.push_back(where + ": \"" + part + "\" — пары 1.." +
                               std::to_string(SLOTS_PER_DAY) + ", вес 1..5");
                continue;
            }

            for (int p = a; p <= b; ++p) {
                result[d * SLOTS_PER_DAY + p - 1] = w;
            }
        } else {
            errors.push_back(where + ": не удалось разобрать \"" + part + "\"");
        }
    }

    return {std::move(result), std::move(errors)};
}

// Парсинг чётности недели
inline Parity parse_parity(const std::string& text) {
    std::string norm = normalize(text);

    if (norm.empty() || norm == "каждая" || norm == "каждую" ||
        norm == "все" || norm == "обе" || norm == "0" || norm == "both") {
        return Parity::Both;
    }
    if (norm == "нечет" || norm == "нечетная" || norm == "нечетные" ||
        norm == "нечетн" || norm == "н" || norm == "1" || norm == "odd") {
        return Parity::Odd;
    }
    if (norm == "чет" || norm == "четная" || norm == "четные" ||
        norm == "четн" || norm == "ч" || norm == "2" || norm == "even") {
        return Parity::Even;
    }

    return Parity::Both;
}

// Парсинг типа занятия
inline ClassKind parse_kind(const std::string& text, int n_groups) {
    std::string norm = normalize(text);

    if (norm.empty()) {
        return n_groups > 1 ? ClassKind::Lecture : ClassKind::Practice;
    }

    if (norm == "лекция" || norm == "лекции" || norm == "лек" || norm == "lecture") {
        return ClassKind::Lecture;
    }
    if (norm == "практика" || norm == "практическая" || norm == "практ" ||
        norm == "пр" || norm == "семинар" || norm == "practice") {
        return ClassKind::Practice;
    }
    if (norm == "лабораторная" || norm == "лабораторное" || norm == "лаб" ||
        norm == "лр" || norm == "lab") {
        return ClassKind::Lab;
    }

    return n_groups > 1 ? ClassKind::Lecture : ClassKind::Practice;
}

// Парсинг boolean (да/нет)
inline bool parse_bool(const std::string& text) {
    std::string norm = normalize(text);
    return norm == "да" || norm == "д" || norm == "yes" || norm == "y" ||
           norm == "true" || norm == "1" || norm == "+" || norm == "x";
}

// Разделение строки по разделителю
inline std::vector<std::string> split_string(const std::string& s, char delimiter) {
    std::vector<std::string> result;
    std::stringstream ss(s);
    std::string item;
    while (std::getline(ss, item, delimiter)) {
        size_t start = item.find_first_not_of(" \t");
        size_t end = item.find_last_not_of(" \t");
        if (start != std::string::npos) {
            result.push_back(item.substr(start, end - start + 1));
        }
    }
    return result;
}

} // namespace data_parser
