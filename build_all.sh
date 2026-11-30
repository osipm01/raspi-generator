#!/bin/bash

# ============================================================
# Скрипт сборки проекта rasp-module под Linux и Windows
# ============================================================

set -e  # Остановка при ошибке

# Цвета для вывода
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

PROJECT_DIR="$(pwd)"
BUILD_LINUX="build-linux"
BUILD_WIN="build-win"

echo -e "${BLUE}========================================${NC}"
echo -e "${BLUE} Сборка rasp-module (Linux + Windows)${NC}"
echo -e "${BLUE}========================================${NC}"
echo ""

# ============================================================
# Проверка зависимостей
# ============================================================
check_dependencies() {
    echo -e "${YELLOW}🔍 Проверка зависимостей...${NC}"

    # Проверяем cmake
    if ! command -v cmake &> /dev/null; then
        echo -e "${RED}❌ cmake не установлен${NC}"
        exit 1
    fi

    # Проверяем g++ для Linux
    if ! command -v g++ &> /dev/null; then
        echo -e "${RED}❌ g++ не установлен${NC}"
        exit 1
    fi

    # Проверяем MinGW для Windows
    if ! command -v x86_64-w64-mingw32-g++ &> /dev/null; then
        echo -e "${YELLOW}⚠️  MinGW не найден. Сборка Windows будет пропущена.${NC}"
        echo -e "${YELLOW}   Установи: sudo apt install mingw-w64${NC}"
        SKIP_WIN=true
    else
        SKIP_WIN=false
    fi

    # Проверяем GTKmm для Linux GUI
    if pkg-config --exists gtkmm-3.0; then
        echo -e "${GREEN}✅ GTKmm-3.0 найден (Linux GUI будет собран)${NC}"
    else
        echo -e "${YELLOW}⚠️  GTKmm-3.0 не найден. Linux GUI не будет собран.${NC}"
        echo -e "${YELLOW}   Установи: sudo apt install libgtkmm-3.0-dev${NC}"
    fi

    echo ""
}

# ============================================================
# Сборка под Linux
# ============================================================
build_linux() {
    echo -e "${BLUE}🐧 Сборка под Linux...${NC}"

    # Очищаем старую сборку
    if [ -d "$BUILD_LINUX" ]; then
        echo "  Удаление старой сборки..."
        rm -rf "$BUILD_LINUX"
    fi

    mkdir -p "$BUILD_LINUX"
    cd "$BUILD_LINUX"

    # Конфигурация
    echo "  Конфигурация CMake..."
    cmake .. -DCMAKE_BUILD_TYPE=Release

    # Сборка
    echo "  Компиляция..."
    make -j$(nproc)

    cd "$PROJECT_DIR"

    echo -e "${GREEN}✅ Linux сборка завершена${NC}"
    echo ""
}

# ============================================================
# Сборка под Windows (кросс-компиляция)
# ============================================================
build_windows() {
    if [ "$SKIP_WIN" = true ]; then
        echo -e "${YELLOW}⏭️  Пропуск сборки Windows (MinGW не установлен)${NC}"
        echo ""
        return
    fi

    echo -e "${BLUE}🪟 Сборка под Windows (кросс-компиляция)...${NC}"

    # Очищаем старую сборку
    if [ -d "$BUILD_WIN" ]; then
        echo "  Удаление старой сборки..."
        rm -rf "$BUILD_WIN"
    fi

    mkdir -p "$BUILD_WIN"
    cd "$BUILD_WIN"

    # Конфигурация с кросс-компиляторами
    echo "  Конфигурация CMake (MinGW)..."
    cmake .. \
        -DCMAKE_SYSTEM_NAME=Windows \
        -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc \
        -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++ \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_GUI=OFF

    # Сборка
    echo "  Компиляция..."
    make -j$(nproc)

    cd "$PROJECT_DIR"

    echo -e "${GREEN}✅ Windows сборка завершена${NC}"
    echo ""
}

# ============================================================
# Вывод результатов
# ============================================================
show_results() {
    echo -e "${BLUE}========================================${NC}"
    echo -e "${BLUE} Результаты сборки${NC}"
    echo -e "${BLUE}========================================${NC}"
    echo ""

    # Linux
    echo -e "${GREEN}🐧 Linux:${NC}"
    if [ -f "$BUILD_LINUX/librasp_module.so" ]; then
        echo "  ✅ Библиотека: $BUILD_LINUX/librasp_module.so"
        ls -lh "$BUILD_LINUX/librasp_module.so" | awk '{print "     Размер:", $5}'
    fi
    if [ -f "$BUILD_LINUX/rasp_gui" ]; then
        echo "  ✅ GUI: $BUILD_LINUX/rasp_gui"
        ls -lh "$BUILD_LINUX/rasp_gui" | awk '{print "     Размер:", $5}'
    fi
    echo ""

    # Windows
    if [ "$SKIP_WIN" = false ]; then
        echo -e "${GREEN}🪟 Windows:${NC}"
        if [ -f "$BUILD_WIN/libscheduler_lib.dll" ] || [ -f "$BUILD_WIN/scheduler_lib.dll" ]; then
            DLL_NAME=$(ls "$BUILD_WIN"/*.dll 2>/dev/null | head -1)
            if [ -n "$DLL_NAME" ]; then
                echo "  ✅ DLL: $DLL_NAME"
                ls -lh "$DLL_NAME" | awk '{print "     Размер:", $5}'
            fi
        else
            echo "  ❌ DLL не найдена"
        fi
        echo ""
    fi

    echo -e "${BLUE}========================================${NC}"
    echo -e "${GREEN}✨ Сборка завершена успешно!${NC}"
    echo -e "${BLUE}========================================${NC}"
}

# ============================================================
# Главная функция
# ============================================================
main() {
    # Проверяем, что мы в корне проекта
    if [ ! -f "CMakeLists.txt" ]; then
        echo -e "${RED}❌ Ошибка: CMakeLists.txt не найден. Запусти скрипт из корня проекта.${NC}"
        exit 1
    fi

    check_dependencies
    build_linux
    build_windows
    show_results
}

# Запуск
main
