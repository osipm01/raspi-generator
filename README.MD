Вот готовый, профессионально оформленный `README.md` для твоего проекта. Он охватывает сборку на обеих платформах, кросс-компиляцию и использование в Python.

Просто создай файл `README.md` в корне проекта и вставь туда этот текст:

```markdown
# rasp-module

Высокопроизводительный генетический алгоритм для составления университетского расписания. Проект является портом с Python на **C++17** и компилируется в динамическую библиотеку (`.dll` / `.so`) для бесшовной и быстрой интеграции с Python.

## 🚀 Особенности

- **C++17**: Использование современных стандартов C++ (`constexpr`, `std::optional`, `std::string_view`).
- **Кроссплатформенность**: Единый код собирается в `.so` на Linux и `.dll` на Windows.
- **Оптимизация**: Критические структуры данных (отслеживание занятости) переписаны с использованием плоских массивов вместо хеш-таблиц, что дает ускорение в десятки раз по сравнению с Python.
- **Простая интеграция**: Экспорт функций через `extern "C"`, вызов из Python через стандартный `ctypes` без необходимости писать C++ обертки (pybind11 и т.д.).

## 📁 Структура проекта

```text
rasp-module/
├── CMakeLists.txt          # Настройки сборки CMake
├── README.md
├── include/                # Заголовочные файлы
│   ├── constants.h         # Константы, веса штрафов, enum
│   ├── models.h            # Структуры данных (Teacher, Group, Room, Lesson)
│   ├── scheduler_core.h    # Контекст, генерация данных, утилиты
│   ├── scheduler_fitness.h # Функция оценки (Fitness)
│   └── scheduler_ga.h      # Генетические операторы и цикл GA
└── src/
    └── dll_main.cpp        # Точка входа, экспорт функций для C/Python
```

## 🛠 Сборка

Для сборки требуется **CMake 3.15+** и компилятор с поддержкой **C++17** (GCC, Clang или MSVC).

### 1. Сборка на Linux (создание `.so`)

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
```
*Результат: `build/librasp_module.so`*

### 2. Сборка на Windows (создание `.dll`)

```cmd
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A x64
cmake --build . --config Release
```
*Результат: `build/Release/rasp_module.dll`*

### 3. Кросс-компиляция (Сборка Windows DLL на Linux)

Если у вас Linux, но нужна `.dll` для Windows, используйте **MinGW**:

```bash
# Установка MinGW (Ubuntu/Debian)
sudo apt install mingw-w64

# Сборка
mkdir build-win && cd build-win
cmake .. -DCMAKE_SYSTEM_NAME=Windows \
         -DCMAKE_C_COMPILER=x86_64-w64-mingw32-gcc \
         -DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-g++
make -j$(nproc)
```
*Результат: `build-win/librasp_module.dll` (или `rasp_module.dll`)*

> **⚠️ Важно для кросс-компиляции:** 
> Собранный `.dll` зависит от библиотек MinGW. Чтобы он работал на Windows без установки дополнительных пакетов, скопируйте рядом с ним файлы из `/usr/x86_64-w64-mingw32/bin/`:
> - `libstdc++-6.dll`
> - `libgcc_s_seh-1.dll`
> - `libwinpthread-1.dll`

## 🐍 Использование в Python

Библиотека вызывается через стандартный модуль `ctypes`. 

```python
import ctypes
import os

# 1. Загрузка библиотеки
# Укажите правильный путь и расширение (.so для Linux, .dll для Windows)
LIB_PATH = os.path.abspath("build/librasp_module.so")  # или rasp_module.dll
lib = ctypes.CDLL(LIB_PATH)

# 2. Настройка типов аргументов и возвращаемых значений
lib.run_scheduler_c.argtypes = [
    ctypes.c_int,  # n_teachers
    ctypes.c_int,  # n_groups
    ctypes.c_int,  # n_rooms
    ctypes.c_int,  # pop_size
    ctypes.c_int,  # generations
    ctypes.c_uint  # seed
]
lib.run_scheduler_c.restype = ctypes.c_void_p

lib.free_schedule_result.argtypes = [ctypes.c_void_p]
lib.free_schedule_result.restype = None

# 3. Описание структуры результата (должно совпадать с C++)
class ScheduleResult(ctypes.Structure):
    _fields_ = [
        ("data", ctypes.POINTER(ctypes.c_int)),
        ("length", ctypes.c_int),
        ("best_score", ctypes.c_int),
        ("conflicts", ctypes.c_int)
    ]

def main():
    print("Запуск генетического алгоритма...")
    
    # Вызов C++ функции: 50 преподавателей, 40 групп, 30 аудиторий, 
    # популяция 60, 100 поколений, seed=42
    res_ptr = lib.run_scheduler_c(50, 40, 30, 60, 100, 42)
    
    # Преобразуем указатель в структуру
    res = ctypes.cast(res_ptr, ctypes.POINTER(ScheduleResult)).contents
    
    print(f"✅ Лучший скор: {res.best_score}")
    print(f"⚠️ Конфликтов: {res.conflicts}")
    
    # Чтение массива расписания [slot0, room0, slot1, room1, ...]
    schedule = []
    for i in range(res.length // 2):
        slot = res.data[i * 2]
        room = res.data[i * 2 + 1]
        schedule.append((slot, room))
        
    print(f"📅 Первые 5 пар: {schedule[:5]}")
    
    # 🗑 ОСВОБОЖДЕНИЕ ПАМЯТИ (Обязательно!)
    lib.free_schedule_result(res_ptr)
    print("Память успешно освобождена.")

if __name__ == "__main__":
    main()
```

## ⚙️ Настройка параметров

Параметры генерации данных и веса штрафов находятся в файле `include/constants.h`. 
Основные веса:
- `W_CONFLICT_*`: Штрафы за накладки (преподаватель, группа, аудитория).
- `W_GAP`, `W_GAP_BIG`: Штрафы за "окна" в расписании.
- `W_DIFF_BUILDING_ADJ_*`: Штрафы за переходы между разными корпусами (ансамблями).

## 📄 Лицензия

MIT License. Используйте свободно.
```

### Что делать дальше:
1. Сохрани этот файл в корне проекта.
2. Попробуй собрать проект на Linux: `mkdir build && cd build && cmake .. && make`.
3. Если сборка пройдет успешно, запусти Python-скрипт из README, чтобы проверить, что DLL корректно вызывается и возвращает данные.

Если при сборке или запуске Python возникнут ошибки — скидывай текст ошибки, разберем!
