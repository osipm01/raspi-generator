cmake_minimum_required(VERSION 3.15)
project(rasp_module VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ============================================================
# Настройки для кросс-компиляции и разных платформ
# ============================================================
if(WIN32)
    # Автоматически экспортировать все функции из DLL
    set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
else()
    # Нативная сборка под Linux
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# Оптимизация для Release
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    if(MSVC)
        add_compile_options(/O2 /GL)
        add_link_options(/LTCG)
    else()
        add_compile_options(-O3 -march=native)
    endif()
endif()

# ============================================================
# 1. Библиотека логики (будет и .so, и .dll)
# ============================================================
set(LIB_SOURCES
    src/dll_main.cpp
    # Добавьте сюда остальные .cpp файлы логики, если они есть, например:
    # src/scheduler_core.cpp
    # src/scheduler_fitness.cpp
    # src/scheduler_ga.cpp
    # src/data_parser.cpp
    # src/csv_import.cpp
)

set(LIB_HEADERS
    include/constants.h
    include/models.h
    include/scheduler_core.h
    include/scheduler_fitness.h
    include/scheduler_ga.h
    include/data_parser.h
    include/csv_import.h
)

add_library(scheduler_lib SHARED ${LIB_SOURCES} ${LIB_HEADERS})
target_include_directories(scheduler_lib PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

# ============================================================
# 2. GTK интерфейс (собираем только если найдены зависимости)
# ============================================================
option(BUILD_GUI "Build the GTK user interface" ON)

if(BUILD_GUI)
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(GTKMM QUIET gtkmm-3.0)
    endif()

    if(GTKMM_FOUND)
        message(STATUS "✅ GTKmm found. GUI will be built.")

        # НОВЫЕ ФАЙЛЫ GUI
        set(GUI_SOURCES
            src/gui_main.cpp               # Содержит только функцию main()
            src/gui/scheduler_window.cpp   # Реализация класса SchedulerWindow
        )

        set(GUI_HEADERS
            include/gui/scheduler_window.h # Заголовок класса SchedulerWindow
        )

        add_executable(rasp_gui ${GUI_SOURCES} ${GUI_HEADERS})

        # Подключаем и заголовки библиотеки логики, и заголовки GTKmm
        target_include_directories(rasp_gui PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${GTKMM_INCLUDE_DIRS}
        )

        target_link_directories(rasp_gui PRIVATE ${GTKMM_LIBRARY_DIRS})
        target_link_libraries(rasp_gui PRIVATE scheduler_lib ${GTKMM_LIBRARIES})
        target_compile_options(rasp_gui PRIVATE ${GTKMM_CFLAGS_OTHER})

        # Для Windows: статическая линковка рантайма, чтобы exe был автономным
        if(WIN32 AND MINGW)
            target_link_options(rasp_gui PRIVATE -static-libgcc -static-libstdc++ -static)
        endif()

    else()
        message(WARNING "⚠️  GTKmm-3.0 not found. GUI will NOT be built.")
        message(WARNING "    Установите пакеты: libgtkmm-3.0-dev (Ubuntu/Debian) или gtkmm30 (MSYS2/Arch)")
    endif()
endif()

# ============================================================
# 3. Консольное приложение (тестовый .exe / бинарник)
# ============================================================
add_executable(rasp_cli src/test_cli.cpp)
target_link_libraries(rasp_cli PRIVATE scheduler_lib)

# Статическая линковка ТОЛЬКО для EXE, чтобы он был автономным
if(WIN32 AND MINGW)
    target_link_options(rasp_cli PRIVATE -static-libgcc -static-libstdc++ -static)
endif()

# ============================================================
# Итоговая информация
# ============================================================
message(STATUS "===========================================")
message(STATUS "Project: ${PROJECT_NAME} v${PROJECT_VERSION}")
message(STATUS "Platform: ${CMAKE_SYSTEM_NAME}")
if(WIN32 AND MINGW)
    message(STATUS "Target: Windows (MinGW Cross-Compile)")
endif()
message(STATUS "Build GUI: ${BUILD_GUI} (Found: ${GTKMM_FOUND})")
message(STATUS "===========================================")
