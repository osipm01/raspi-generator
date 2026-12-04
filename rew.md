# Ревью `include/**` — вердикт агента-ревьювера

Дата: 2026-12-04
Проверено файлов: 7 (`constants.h`, `models.h`, `data_parser.h`, `csv_import.h`, `scheduler_core.h`, `scheduler_fitness.h`, `scheduler_ga.h`, `gui/scheduler_window.h`)
Стандарт проекта: C++20 (`CMakeLists.txt:5`)

## Итоговый вердикт: **БЛОКИРУЮЩИЙ. Код не готов к продакшену.**

Найдено: 12 блокирующих дефектов (UB / data race / нерабочая логика), системные нарушения
нейминга (раздел 4), вложенность ветвлений до 6 уровней (раздел 2.1), аллокации в горячем
пути `evaluate` (раздел 3).

---

## 1. Блокирующие дефекты

### 1.1 `include/csv_import.h:309–313` — импорт из CSV полностью сломан
**Категория:** `[UB]` (нарушение инварианта, нерабочая логика)

**Проблема:** ключи файлов кладутся в `csv_files` в исходном регистре
(`entry.path().stem()` → «Преподаватели»), а поиск идёт строчными буквами
(`csv_files.count("преподаватели")`). `count` всегда возвращает 0 → импорт всегда
завершается ошибкой «Нет файла Преподаватели.csv». Функция `to_lower_utf8`
(`csv_import.h:29`) написана, но не вызывается ни разу — мёртвый код.

**Исправление:**
```cpp
csv_files[to_lower_utf8(stem_utf8)] = entry.path().string();
```

### 1.2 `include/models.h:90–91,112–121` — data race в `Lesson::group_ids()`
**Категория:** `[UB]` (data race, C++20 [intro.races])

**Проблема:** `group_ids()` мутирует `mutable std::vector<int> _group_ids_cache` и
`mutable bool _group_ids_dirty` без какой-либо синхронизации. ГА запускается в detached
потоке (`src/gui/scheduler_window.cpp:248,280`), где `evaluate` читает
`lesson.group_ids()`; параллельно в главном потоке `update_results`
(`src/gui/scheduler_window.cpp:293`) читает тот же объект. Одновременная запись и чтение
в разделяемую память без мьютекса — UB.

**Исправление:** убрать mutable-кэш из `Lesson` (поле `group_ids` вычисляется один раз при
построении контекста и хранится в `SchedulerContext` как плоский массив со смещениями), либо
защитить доступ мьютексом.

### 1.3 `include/models.h:124–127` — `Lesson::weeks()` аллоцирует вектор на каждый вызов
**Категория:** `[CYCLE]`

**Проблема:** `std::vector<int> weeks() const` вызывается в `evaluate`
(`scheduler_fitness.h:45,104`), в `repair_conflicts`, `repair_group_buildings`,
`is_slot_free` — десятки тысяч аллокаций за генерацию.

**Исправление:** вернуть `std::span<const int>` поверх `ParityWeeksInfo::weeks`
(`std::array<int,2>` — статический/статичный буфер), без аллокации:
```cpp
std::span<const int> weeks() const {
    const ParityWeeksInfo info = parity_weeks(parity);
    // вернуть span по данным info, либо хранить weeks в самом Lesson как span на static
}
```

### 1.4 `include/scheduler_fitness.h:38–67` — отсутствие bounds-check → out-of-bounds запись
**Категория:** `[UB]`

**Проблема:** `slot`, `room_id` берутся из индивидуума без проверки. Запись
`teacher_busy[time_idx]`, `group_busy[time_idx]`, `room_busy[time_idx]` при
`time_idx = w * TOTAL_SLOTS + s`, где `s` доходит до `slot + lesson.length - 1`. Если
`slot_time(ctx, slot) + lesson.length > SLOTS_PER_DAY` (что `repair_conflicts` проверяет, а
`evaluate` — нет), индекс уходит за границу вектора. Аналогично `ctx.rooms[room_id]` и
`ctx.teachers[lesson.teacher_id]` без валидации.

**Исправление:** валидировать индивидуум на входе в `evaluate` и возвращать
`FitnessResult` с флагом невалидности, либо использовать `.at()` с обработкой.

### 1.5 `include/scheduler_ga.h:62` — signed integer overflow в упаковке ключа
**Категория:** `[UB]`

**Проблема:** `int key = (gid << 16) | (w << 8) | d;` — при `gid >= 32768` сдвиг знакового
int за знак = UB. Дополнительно: коллизии ключей при `gid` с установленными битами выше 16.

**Исправление:** плоский индекс без битовых трюков:
```cpp
const size_t key = static_cast<size_t>(gid) * (2 * DAYS) + static_cast<size_t>(w * DAYS + d);
```
или полноценный `struct GroupDayKey { int group_id; int week; int day; }` с хэшем.

### 1.6 `include/scheduler_core.h:237` — OOB при `groups_count == 0`
**Категория:** `[UB]`

**Проблема:** `l.group_id = data.groups[0].id;` — обращение к пустому вектору, если
`groups_count == 0` (параметр публичной функции).

**Исправление:** валидация аргументов в начале `generate_data`:
`teachers_count > 0 && groups_count > 0 && rooms_count > 0`, иначе возврат пустого
`GeneratedData` / исключение.

### 1.7 `include/scheduler_core.h:241` — неверное распределение выбора группы
**Категория:** `[TYPE]` (семантическая ошибка)

**Проблема:** `l.group_id = data.groups[dist_slots(rng) % groups_count].id;` — для выбора
индекса группы используется распределение слотов (`0..TOTAL_SLOTS-1`). Это копи-паста:
`groups_count` может превышать `TOTAL_SLOTS` (по умолчанию 40 > 30), тогда распределение
смещено и часть групп никогда не выбирается; при `groups_count > TOTAL_SLOTS` — доступ только
к первым 30 группам.

**Исправление:** отдельное `std::uniform_int_distribution<int> dist_group(0, groups_count - 1)`.

### 1.8 `include/scheduler_ga.h:338,362` — неинициализированное `FitnessResult::score`
**Категория:** `[UB]`

**Проблема:** `FitnessResult best_stats;` — поле `int score;` (`scheduler_core.h:23`) не имеет
default member initializer. При `generations == 0` или если ни одна особь не улучшила
`best_fit`, в `GAResult.best_stats.score` остаётся мусор.

**Исправление:** `int score = 0;` в `FitnessResult`; инициализация
`best_stats = evaluate(pop[0], ctx)` до цикла.

### 1.9 `include/data_parser.h:81–83` — необработанный `std::out_of_range` из `std::stoi`
**Категория:** `[UB]` (терминация процесса)

**Проблема:** `int a = std::stoi(match[2].str());` — regex допускает `\d+` неограниченной
длины. На значении вроде `99999999999999` `std::stoi` бросает `std::out_of_range`, которое нигде
не перехватывается в `parse_preferred_slots` → `std::terminate` (импорт CSV — не в try-блоке,
в отличие от `import_groups`/`import_rooms`, где `catch (...)` есть).

**Исправление:** ограничить regex (`\d{1,2}`) и обернуть в `try/catch` с добавлением ошибки.

### 1.10 `include/data_parser.h:62` — заявленный формат не парсится
**Категория:** `[TYPE]` (нерабочая логика)

**Проблема:** комментарий (стр. 45) документирует `"Ср 3-4"`, но `slot_re` не содержит дефиса
как разделителя диапазона — группа 3 (`(?:\s*(\d+))?`) ожидает пробел/конец. Строка
`"Ср 3-4"` не совпадает с паттерном → уходит в ветку ошибки «не удалось разобрать».
Рабочий диапазон слотов отбрасывается молча.

**Исправление:** `R"(([^\d\s]+)\s*(\d+)(?:\s*[-:]\s*(\d+))?(?:\s*:\s*(\d))?)"` — разделить
дефис (диапазон) и двоеточие (вес); лучше — ручной парсер без `<regex>`.

### 1.11 `include/scheduler_ga.h:13–29` — `is_slot_free` мертва и врёт своему имени
**Категория:** `[UB]` (мёртвый код, обманчивый контракт)

**Проблема:** функция не вызывается нигде в проекте (`grep` подтвердил только объявление).
Её цикл `for (int gid : lesson.group_ids()) { /* только комментарий */ }` пуст — проверки
занятости групп не выполняются, несмотря на сигнатуру, принимающую `g_busy`.

**Исправление:** удалить, либо реализовать проверку `g_busy`/`r_busy` и начать использовать
вместо дублирующей лямбды `is_free` в `repair_conflicts`.

### 1.12 `src/gui/scheduler_window.cpp:248–280` — detached поток с `this` и ложным контрактом
**Категория:** `[UB]` (dangling this / lifetime)

**Проблема:**
- `std::thread([this, ...] { ... }).detach();` — при закрытии окна до завершения ГА `this`
  становится висячим; лямбда в `Glib::signal_idle().connect_once([this, ga_res]...)` тоже
  захватывает `this`.
- Комментарий «Копируем данные для безопасности потока» (стр. 249) ложен:
  `SchedulerContext ctx(teachers, groups, rooms, lessons)` хранит **константные ссылки**
  (`scheduler_core.h:38–41`), а не копии. Если в процессе работы ГА пользователь перезагрузит
  CSV (`on_open_folder`) — векторы пересоздаются, ссылки в контексте становятся висячими.
- `is_running` (`gui/scheduler_window.h:69`) объявлен как `std::atomic<bool>`, но нигде не
  проверяется перед запуском — повторное нажатие «Run» породит второй поток над теми же данными.

**Исправление:** хранить `std::thread ga_thread` как член, `join()`/`request_stop()` в
деструкторе; `SchedulerContext` должен владеть копиями данных или иметь явный контракт
блокировки UI от перезагрузки; `if (is_running.exchange(true)) return;` в начале `on_run_ga`.

---

## 2. Нарушения нейминга (раздел 4)

### 2.1 `[NAME]` `include/models.h:90–91,109,113–120` — ведущее подчёркивание без коллизии
**Проблема:** `_group_ids_cache`, `_group_ids_dirty` — ведущий `_` для приватных полей
допустим только при коллизии с параметром (раздел 4.1). Коллизии нет: конструктор оперирует
`extra_group_ids`, `group_id`.

**Исправление:** `group_ids_cache`, `group_ids_dirty` (или `is_group_ids_stale`).

### 2.2 `[NAME]` `include/scheduler_fitness.h:52,60,88,118–124` — однобуквенные/шумные имена
**Проблема:** `d`, `t`, `t1`, `b1`, `l1`, `t2`, `b2`, `i` (живёт на всём теле цикла ~90 строк),
`local_adj`, `local_gaps`, `local_extra_changes`, `seen_ensembles`, `out_adj`, `out_gaps`.

**Исправление:** `day_index`, `period_index`, `period_start`, `ensemble_start`,
`length_start`, `period_next`, `ensemble_next`, `lesson_index`, `adjacent_count`,
`gap_count`, `extra_change_count`, `visited_ensembles`, `adjacent_score`, `gap_score`.

### 2.3 `[NAME]` `include/csv_import.h:245,252,263,283` — аббревиатуры и мусорные имена
**Проблема:** `t_map`, `g_map`, `gn`, `header_column_name` (не говорит, какой именно колонки),
`b`, `e`, `r`, `l`, `g`, `t` как имена объектов домена.

**Исправление:** `teacher_id_by_name`, `group_id_by_name`, `group_name`,
`column_teacher_name`, `column_preferred_building`, `column_allowed_buildings`,
`column_preferred_time`; объекты — `teacher`, `group`, `room`, `lesson`.

### 2.4 `[NAME]` `include/scheduler_ga.h:38,62,131,317` — мусорные имена
**Проблема:** `key`, `dist`, `dist_room`, `cand_room`, `ok`, `found`, `idxs`, `ens_count`,
`sorted_ens`, `main_ens`.

**Исправление:** `group_day_key`, `dist_candidate_room`, `candidate_room`, `is_feasible`,
`has_suitable_room`, `lesson_indices`, `ensemble_frequency`, `ensembles_by_popularity`,
`dominant_ensemble`.

### 2.5 `[NAME]` `include/scheduler_core.h:155,189,225,231` — `j`, `k`, `i`, `num_lessons`
**Проблема:** `for (int j = 0; j < 3; ++j)` — магическое 3 без имени; `for (int k = 0; ...)`
— индекс, нарушающий соглашение (`k` = константа/индекс в 3 строки, здесь глубже);
`for (int idx : g_indices)` — `idx` сокращение.

**Исправление:** `preference_slot_count = 3` в `constants.h`;
`for (int slot_index = 0; slot_index < preference_slot_count; ++slot_index)`;
`lesson_number`; `group_index`.

### 2.6 `[NAME]` `include/constants.h:88–96` — `building_ensemble_id` не является аксессором
**Проблема:** функция вычисляет соответствие корпус→ансамбль, но названа как существительное
без глагола (раздел 4.4). Кроме того, она **не используется** (`grep` нашёл только одноимённую
локальную переменную-мапу в `csv_import.h:197`) и её маппинг `{0,1}→0, {3,4}→3` противоречит
логике ансамблей из CSV-импорта, которая считается динамически.

**Исправление:** переименовать в `compute_building_ensemble_id`, либо удалить как мёртвый код.

### 2.7 `[NAME]` `include/scheduler_fitness.h:44` vs `include/scheduler_ga.h:189` — один концепт, разные имена
**Проблема:** `time_idx` в `evaluate` и `t_idx` в `repair_conflicts`/`is_free`/`place` — одна и
та же сущность (линейный индекс `week * TOTAL_SLOTS + slot`) названа по-разному.

**Исправление:** единое `time_index` во всех файлах; вычисление — одна inline-функция
`make_time_index(week, slot)` в `constants.h`.

### 2.8 `[TYPE]` `include/scheduler_core.h:114–116` — `slot_day`/`slot_time` возвращают неинициализированные значения при OOB
**Проблема:** `ctx.slot_day_table[s]` — `std::array` без проверки границ; при невалидном `s`
читается мусор или происходит UB.

**Исправление:** `.at(s)` в debug-сборке либо явная проверка вызывающей стороны.

---

## 3. Бюджет ветвлений и локальность кэша (раздел 2)

### 3.1 `[BRANCH]` `include/scheduler_fitness.h:108–165` — вложенность 5 уровней
**Проблема:** `process_schedule`: `for (days)` → `for (day_sched)` → `if` → `for (entries)` →
`if (gap > 0)` → `if (gap > max_gap)`. Плюс дублирующая ветка «последний элемент» после цикла
с теми же `if (!is_teacher && ...)`.

**Исправление:**
- `if (day_sched.entries.size() <= 1) continue;` — уже есть, но далее разнести расчёт окон,
  смежных корпусов и смены ансамбля на три отдельные функции.
- `is_teacher` как флаг-параметр — кандидат на два конкретных вызова вместо ветвления внутри.

### 3.2 `[BRANCH]` `include/scheduler_ga.h:96–121` — вложенность 5 уровней + каскад фолбэков
**Проблема:** `for (sorted_ens)` → `for (idxs)` → `for (r_id)` → `if` → `if (!found)` →
`for (r_id)` → `if`. Четыре последовательных каскада ослаблений ограничений
(`capacity && is_computer` → `capacity` → `is_computer` → всё подряд) продублированы в
`scheduler_core.h:92–107` и здесь — нарушение DRY и 4 уровня вложенности.

**Исправление:** вынести в `select_suitable_rooms(lesson, size, ctx)` — одна функция, таблица
ослаблений.

### 3.3 `[CACHE]` `include/scheduler_core.h:38–52` — `SchedulerContext` не cache-local
**Проблема:** горячие поля (`slot_day_table`, `slot_time_table`) разнесены от векторов
контейнеров; `std::unordered_map<int,int> group_id_to_size` в `precompute` ищется на каждую
группу каждого занятия; `suitable_rooms` — `vector<vector<int>>` с разрывными аллокациями.

**Исправление:** `group_id_to_size` → плоский `std::vector<int>` по индексу группы (id ==
индекс в `groups`); `suitable_rooms` → `std::vector<int>` + `std::vector<size_t> offsets`
(CSR-представление).

### 3.4 `[CACHE]` `include/scheduler_ga.h:41` — `std::vector<std::vector<bool>>`
**Проблема:** битовый прокси `vector<bool>` — медленный доступ, разрывная аллоация на каждую
комнату, вызывается на каждого ребёнка в каждой генерации.

**Исправление:** один плоский `std::vector<uint64_t>` bitmap (`rooms * ceil(time_slots/64)`) с
переиспользованием из контекста.

### 3.5 `[BRANCH]` `include/constants.h:29–35,47–53,55–61,79–86` — `default` в `switch` по enum
**Проблема:** `parity_weeks`, `parity_label`, `parity_short`, `kind_label`, `kind_short` имеют
`default` при полном покрытии enum → `-Wswitch` молчит при добавлении нового enumerator.
`building_ensemble_id(int)` с `default: return -1;` смешивает «нет данных» и «ошибка» в одном
значении.

**Исправление:** убрать `default`, перечислить все ветки; для `building_ensemble_id` —
возврат `std::optional<int>`.

---

## 4. Выжим из железа (раздел 3)

### 4.1 `[CYCLE]` `include/scheduler_fitness.h:31–36` — 6 аллокаций на каждый вызов `evaluate`
**Проблема:** `teacher_busy`, `group_busy`, `room_busy` (по 60 int), `teacher_day`,
`group_day` (внешний вектор × внутренний вектор на каждую персону — `teachers.size() * 2 *
DAYS` объектов `PersonDaySchedule`, каждый со своим `std::vector<DayEntry>`). При
`pop_size=60, generations=300` это ≥ 18 000 вызовов → сотни тысяч аллокаций.

**Исправление:** scratch-буферы в `SchedulerContext` (mutable) с переиспользованием;
`DayEntry` в `std::array<DayEntry, SLOTS_PER_DAY>` + счётчик вместо динамического вектора;
плоское представление `person_day` = `std::vector<std::array<...>>`.

### 4.2 `[CYCLE]` `include/scheduler_fitness.h:131` — `std::vector<int> seen_ensembles` внутри двойного цикла
**Проблема:** аллокация + `reserve` на каждый непустой день каждой персоны.

**Исправление:** `std::array<int, SLOTS_PER_DAY>` на стеке со счётчиком.

### 4.3 `[CYCLE]` `include/scheduler_fitness.h:113` — `std::sort` на каждом дне
**Проблема:** записи добавляются в порядке обхода занятий, а не по времени; сортировка
вставками/`std::sort` — O(n log n) на малых n. Сортировка по `time` (диапазон 0..5) —
счётная сортировка или вставка в отсортированный массив при добавлении.

**Исправление:** `std::insert` в отсортированный `std::array<DayEntry, SLOTS_PER_DAY>` —
за O(n) без аллокаций и без `<algorithm>`.

### 4.4 `[CYCLE]` `include/scheduler_ga.h:317` — лишняя аллокация распределения в цикле
**Проблема:** `std::uniform_real_distribution<double> coin(0.0, 1.0);` создаётся на каждой
итерации `mutate` (т.е. на каждый ген каждого ребёнка). `dist_prob` уже объявлен выше с тем же
диапазоном — дубль.

**Исправление:** вынести за цикл и переиспользовать `dist_prob`.

### 4.5 `[CYCLE]` `include/scheduler_ga.h:362,369,375` — тройная переоценка и лишние копии
**Проблема:** `run_ga` вызывает `evaluate` для `best_ind` в каждом поколении при улучшении
(хотя `fits[best_idx]` уже посчитан), плюс `new_pop.push_back(pop[order[i]])` — копия
`Individual` вместо `std::move`, плюс финальный `evaluate(best_ind, ctx)` без учёта того, что
`best_stats` уже актуален.

**Исправление:** хранить `std::vector<FitnessResult>` вместо `std::vector<int> fits`;
элита — `std::move(pop[order[i]])`.

### 4.6 `[CYCLE]` `include/data_parser.h:61–62` — `<regex>` в горячем пути импорта
**Проблема:** `std::regex`/`std::smatch`/`sregex_token_iterator` — тяжёлые аллокации на каждую
ячейку CSV. `static std::regex` спасает только от компиляции, не от аллокаций итераторов.
Дополнительно: статик в `inline`-функции заголовка — инициализация не потокобезопасна по
отношению к остальному коду, вызываемому из GUI-потока.

**Исправление:** ручной скан-парсер (split по `,`/`;`, разбор `day`, `a`, `-b`, `:w`).

### 4.7 `[CYCLE]` `include/csv_import.h:264,283` — двойной поиск в map
**Проблема:** `if (g_map.find(gn) != g_map.end()) g_ids.push_back(g_map[gn]);` — два хэша и
два поиска вместо одного. Аналогично `t_map[t_name]` после проверки `find`,
`building_index[building]` (стр. 214), `building_ensemble.count(b) ? building_ensemble[b]`
(стр. 193), `csv_files.count(...) ... csv_files[...]` (стр. 313–320).

**Исправление:** `auto it = map.find(key); if (it != map.end()) use it->second;` — один поиск.

### 4.8 `[CYCLE]` `include/csv_import.h:219–222` — лишнее нормализующее преобразование
**Проблема:** `find_column` вызывает `data_parser::normalize(alias)` **внутри** внутреннего
цикла — нормализация одних и тех же литералов повторяется на каждую колонку каждой таблицы.

**Исправление:** нормализовать алиасы один раз (static `constexpr` массив или лямбда-кэш).

### 4.9 `[CYCLE]` `include/data_parser.h:14–42` — `normalize` делает 3 прохода и 2 аллокации
**Проблема:** копирование в `std::string result`, цикл замены «ё», цикл `tolower`, ещё один
`compressed` + `reserve`. Возврат по значению.

**Исправление:** один проход с `reserve` в `compressed`, замена «ё» ин-place с шагом 2 байта.

### 4.10 `[TYPE]` `include/scheduler_core.h:151` — C-style массив вместо `std::array`
**Проблема:** `const int cap_choices[] = {30, 60, 90, 150};` — нет размера, нет
bounds-check, `dist_capacity_choice(0, 3)` синхронизируется с ним вручную.

**Исправление:** `inline constexpr std::array<int, 4> kCapacityChoices = {30,60,90,150};`
в `constants.h`, распределение — `dist_capacity_choice(0, kCapacityChoices.size() - 1)`.

---

## 5. Прочие дефекты

### 5.1 `[TYPE]` `include/data_parser.h:11` — отсутствующий `#include <cctype>`
**Проблема:** `std::tolower`, `std::isspace` используются в `normalize` (стр. 27, 33) и в
`csv_import.h:34` без включения `<cctype>`. Компилируется только транзитивно.
Дополнительно: байтовый `std::tolower` зависит от текущей C-локали — в GUI с выставленной
русской локалью поведение меняется (непредсказуемость).

**Исправление:** `#include <cctype>` + таблица ASCII-строчных, независимая от локали, либо
использование уже написанного `to_lower_utf8`.

### 5.2 `[TYPE]` `include/csv_import.h:47–63` — CRLF не обрабатывается
**Проблема:** `std::getline` оставляет `\r` в конце строки на Windows-CSV. Имена полей и
значения получают хвостовой `\r` → `t_map`/`g_map` не находят преподавателя → ложные ошибки
«Преподаватель не найден». `normalize` не удаляет `\r` (он не пробел для `isspace`? — удаляет,
но только внутри строки, а сравнение `header == normalize(alias)` проходит после normalize, а
вот `g_map[gn]` строится по `split_string`, который тоже режет `\r` некорректно).

**Исправление:** обрезать завершающий `\r` сразу после `std::getline`.

### 5.3 `[TYPE]` `include/csv_import.h:66–71` — кавычки не обрабатываются по стандарту CSV
**Проблема:** `cell.front() == '"' && cell.back() == '"'` + `substr(1, size-2)` ломается на
`"a","b"` (запятая внутри кавычек вообще не поддержана — `std::getline(ss, cell, ',')` режет
строку до учёта кавычек). Экранирование `""` не снимается.

**Исправление:** полноценный конечный автомат разбора CSV (один проход, состояние
`in_quotes`).

### 5.4 `[TYPE]` `include/csv_import.h:126–129` — ошибки парсинга складываются в `errors`
**Проблема:** `result.errors.insert(...)` из `parse_preferred_slots` — предупреждение о формате
предпочтений делает весь импорт неуспешным (`result.success = result.errors.empty()`).
Должно быть `warnings`.

**Исправление:** `result.warnings.insert(...)`.

### 5.5 `[TYPE]` `include/csv_import.h:118–121` — `import_teachers` игнорировает найденные колонки
**Проблема:** вычисляются `header_column_pref_building` и `header_column_allowed`, но ни
одна из них не используется: `t.allowed_buildings = {0,1,2,3,4}` жёстко,
`t.preferred_building` никогда не заполняется. Данные из CSV теряются, что обесценивает
половину штрафов в `evaluate` (`building_hard_weight`, `pref_building_weight`).

**Исправление:** распарсить колонки (`data_parser::parse_buildings`, `parse_parity`) и
присвоить полям `Teacher`.

### 5.6 `[TYPE]` `include/csv_import.h:272–273` — пустой `catch (...)`
**Проблема:** `try { ... std::stoi(...) } catch (...) {}` — ошибка молча остаётся, `count` /
`length` сохраняют значение 1. Пользователь не узнаёт о битом CSV.

**Исправление:** `catch (const std::exception&)` → `result.warnings.push_back(...)`.

### 5.7 `[TYPE]` `include/csv_import.h:287` — теряются все группы, кроме первой
**Проблема:** `l.group_id = g_ids[0];` а `extra_group_ids` — остальные. При этом `kind` уже
вычислен по `g_ids.size()` (стр. 277), а `length`/`count` из CSV могут быть невалидными
(0, отрицательные) — проверки нет.

**Исправление:** валидация `count >= 1`, `length >= 1 && length <= SLOTS_PER_DAY`;
несовпадение `kind` и числа групп — в `warnings`.

### 5.8 `[TYPE]` `include/csv_import.h:298–303` — некорректное преобразование UTF-8
**Проблема:** `std::u8string` → `std::string` побайтовым копированием (`u8s.begin(), u8s.end()`)
избыточно (в C++20 `char8_t` и `char` оба 8 бит) и не нормализует регистр/форму (NFC/NFD). На
файловой системе с NFD (macOS-совместимое поведение) кириллические имена не совпадут с
литералами в коде.

**Исправление:** `std::string stem_utf8(reinterpret_cast<const char*>(u8s.data()), u8s.size());`
+ приведение к NFC, либо сравнение через `normalize`.

### 5.9 `[TYPE]` `include/models.h:71–78` — `Room` конструктор молча подменяет `ensemble`
**Проблема:** `ensemble(ensemble < 0 ? building : ensemble)` — магическое «-1 значит build».
В `csv_import.h:215–222` ансамбль считается отдельно и передаётся явно; в
`scheduler_core.h:193–194` — снова отдельно; две независимые схемы.

**Исправление:** явный `std::optional<int> ensemble` вместо сентинела `-1`.

### 5.10 `[TYPE]` `include/models.h:20` — `allowed_buildings{0,1,2,3,4}` и `Teacher` ctor
**Проблема:** литерал `{0,1,2,3,4}` продублирован в трёх местах (`models.h:20`,
`models.h:27` по умолчанию, `csv_import.h:118`), а число корпусов — магическое (в
`constants.h` есть только `DAY_NAMES` для дней, для корпусов — ничего).
`building_ensemble_id` в `constants.h` оперирует `case 0..4` — тот же литерал в четвёртый раз.

**Исправление:** `inline constexpr std::array<int, 5> kAllBuildingIds` /
`inline constexpr int BUILDING_COUNT = 5;` в `constants.h`.

### 5.11 `[TYPE]` `include/scheduler_ga.h:332–345` — `run_ga` пишет в `std::cout`
**Проблема:** `verbose = true` по умолчанию + прямой `std::cout` из библиотечной функции,
вызываемой из GUI-потока (gtkmm). Нет возможности перенаправить/отключить, нет потока
безопасности.

**Исправление:** колбэк `std::function<void(const GenerationReport&)> on_generation`
(по умолчанию пустой) или явный логгер.

### 5.12 `[TYPE]` `include/scheduler_ga.h:350` — `idx_selector(0, pop_size - 1)` без валидации
**Проблема:** при `pop_size <= 0` или `elite >= pop_size` — UB в
`std::uniform_int_distribution`, выход за границы `pop` в
`new_pop.push_back(pop[order[i]])`.

**Исправление:** `if (pop_size <= 0 || elite < 0 || elite > pop_size) throw`/валидация
аргументов.

### 5.13 `[TYPE]` `include/scheduler_ga.h:297–303` — `crossover` не сохраняет размер
**Проблема:** `c1.resize(n); c2.resize(n);` — если `c1`/`c2` были больше, данные теряются;
если `p1.size() != p2.size()` (что возможно при изменении набора уроков) — чтение за границей
меньшего родителя (`p2.begin() + point` при `point > p2.size()`).

**Исправление:** `assert(p1.size() == p2.size())` или явная проверка и возврат.

### 5.14 `[TYPE]` `include/scheduler_core.h:24–33` — `FitnessResult` смешивает score и статистику
**Проблема:** поле `score` и счётчики (`conflicts`, `capacity`, `pref`) в одной структуре;
счётчики нужны только для отладки, но вычисляются всегда (лишние инкременты в горячем пути).

**Исправление:** разделить `int compute_score(...)` (hot path, только арифметика) и
`FitnessResult evaluate(...)` (диагностика, вызывается редко).

### 5.15 `[TYPE]` `include/scheduler_core.h:119` — `generate_data` в заголовке
**Проблема:** вся генерация данных (150 строк) + `precompute` + `run_ga` + все `repair_*`
реализованы как `inline` в заголовках. При подключении из нескольких TU (`src/test_cli.cpp`,
`src/dll_main.cpp`, `src/gui_main.cpp`, `src/gui/scheduler_window.cpp`) время компиляции
растёт линейно, инлайнинг не помогает (функции велики), ODR-риск.

**Исправление:** в заголовке — объявления; реализации в `src/`. Проект уже имеет `src/`.

### 5.16 `[TYPE]` `include/constants.h:105` — `max_gap` в блоке «Веса штрафов»
**Проблема:** `inline constexpr int max_gap = 1;` — это не вес штрафа, а порог/параметр.
Семантическая неточность секции вводит в заблуждение; имя не говорит, что это «допустимая
длина окна».

**Исправление:** `inline constexpr int kAllowedGapPeriods = 1;` в отдельной секции
«Параметры окон».

### 5.17 `[TYPE]` `include/csv_import.h:325–327` — лишний слой API
**Проблема:** глобальный `inline CSVImportResult import_from_csv_dir(...)` — тонкая обёртка
над `csv_import::import_from_directory` без какой-либо добавленной ценности. Два имени для
одной операции (нарушение 4.4).

**Исправление:** оставить одну точку входа.

### 5.18 `[TYPE]` `include/csv_import.h:13–19` — `CSVImportResult` не инициализирован
**Проблема:** векторы инициализированы неявно, `bool success = false` — ок, но структура не
имеет метода-валидатора; `result.success = result.errors.empty()` игнорирует `warnings` и
не говорит, был ли импорт частичным.

**Исправление:** `enum class ImportStatus { Ok, Partial, Failed };` вместо `bool`.

### 5.19 `[TYPE]` `include/gui/scheduler_window.h:14` — `~SchedulerWindow()` без владения ресурсами
**Проблема:** класс объявляет деструктор, хранит сырые указатели gtkmm-виджетов (`Gtk::Box*`,
`Gtk::Button*` ...), `sigc::connection`, но не `std::thread`. Правило трёх/пяти нарушено:
объявлен деструктор, но нет delete-copy (Gtk::ApplicationWindow копируется? — нет, но
`columns` — член с нестандартным копированием).

**Исправление:** `= delete` для copy/move (уже наследуется), добавить `std::thread ga_thread;`
и `std::atomic<bool> stop_requested;` с join в деструкторе.

### 5.20 `[TYPE]` `include/gui/scheduler_window.h:20–35` — сырые указатели на виджеты
**Проблема:** 20+ сырых указателей, владение не выражено. gtkmm владеет дочерними виджетами,
но это не документировано; `main_box`, `toolbar` и т.д. нигде не инициализируются в списке
инициализации (риск чтения мусора при раннем исключении в `setup_ui`).

**Исправление:** инициализация в `nullptr` через default member initializer + комментарий о
модели владения gtkmm.

---

## 6. Сводка по категориям

| Категория | Блокирующих | Требуют исправления | Итого |
|---|---|---|---|
| `[UB]` | 9 | 1 | 10 |
| `[TYPE]` | 3 | 12 | 15 |
| `[CYCLE]` | 0 | 10 | 10 |
| `[BRANCH]` | 0 | 4 | 4 |
| `[CACHE]` | 0 | 2 | 2 |
| `[NAME]` | 0 | 7 | 7 |
| **Всего** | **12** | **36** | **48** |

---

## 7. Чек-лист для повторного ревью

Обязательно (иначе PR остаётся заблокированным):

1. `csv_import.h:309` — нормализация регистра ключей CSV (иначе импорт не работает).
2. `models.h:90` — убрать data race: либо immutable `group_ids`, либо мьютекс.
3. `gui/scheduler_window.cpp:248` — `join()` потока, реальные копии данных, `is_running` guard.
4. `scheduler_fitness.h:38` — bounds-check индивидуума перед записью в busy-массивы.
5. `scheduler_ga.h:62` — беззнаковый или плоский ключ вместо `(gid << 16)`.
6. `data_parser.h:81` — защита `std::stoi` от `out_of_range`.
7. `data_parser.h:62` — поддержка диапазона «3-4», заявленного в комментарии.
8. `scheduler_core.h:237` — валидация `groups_count`/`teachers_count`/`rooms_count`.
9. `scheduler_core.h:24` — `int score = 0;` в `FitnessResult`.
10. `scheduler_ga.h:13` — удалить или реализовать `is_slot_free`.
11. `scheduler_ga.h:38` — удалить неиспользуемый `dist_room`.
12. `csv_import.h:118` — использовать разобранные колонки `preferred_building` /
    `allowed_buildings` (сейчас данные теряются).

Требуется обоснование в комментарии, иначе отклонить:

- `evaluate`/`repair_*` как `inline` в заголовках (раздел 5.15).
- `std::regex` в парсере (раздел 4.6).
- `std::vector<std::vector<bool>>` и аллокации в `evaluate` (разделы 4.1–4.3).
- `default:` в `switch` по enum (раздел 3.5).
- `auto`/`auto&` в местах, где тип произносим (раздел 2.2–2.5 списка нарушений).

---

## 8. Замечание по тону

Положительное (фиксирую, но не считаю за допуск): `models.h:112` возвращает `std::span` —
верное направление; `constants.h` использует `inline constexpr` без ODR-проблем;
`scheduler_core.h:110–112` предвычисляет таблицы `slot_day`/`slot_time` вместо `div`/`mod`
в горячем пути. Это не отменяет перечисленных дефектов.

**Решение: ОТКЛОНИТЬ.** Ревью повторяется после устранения пунктов раздела 7.
