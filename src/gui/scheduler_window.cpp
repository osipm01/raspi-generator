#include "gui/scheduler_window.h"
#include <fstream>
#include <stdexcept>

SchedulerWindow::SchedulerWindow(const Glib::RefPtr<Gtk::Application>& app)
    : Gtk::ApplicationWindow(app) {
    set_title("Составитель расписания (C++17)");
    set_default_size(900, 600);
    setup_ui();
    show_all_children();
}

SchedulerWindow::~SchedulerWindow() {
    progress_pulse_conn.disconnect();
    // Дожидаемся фонового потока, чтобы он не обращался к уничтоженному this.
    if (ga_thread.joinable()) ga_thread.join();
}

void SchedulerWindow::setup_ui() {
    // Главный контейнер
    main_box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL, 10);
    add(*main_box);

    // Верхняя панель с кнопками
    toolbar = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 5);
    main_box->pack_start(*toolbar, Gtk::PACK_SHRINK);

    template_button = Gtk::make_managed<Gtk::Button>("📄 Создать шаблон CSV");
    template_button->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_generate_template));
    toolbar->pack_start(*template_button);

    open_button = Gtk::make_managed<Gtk::Button>("📂 Открыть папку с CSV");
    open_button->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_open_folder));
    toolbar->pack_start(*open_button);

    generate_button = Gtk::make_managed<Gtk::Button>("🎲 Сгенерировать данные");
    generate_button->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_generate_data));
    toolbar->pack_start(*generate_button);

    run_button = Gtk::make_managed<Gtk::Button>("▶️ Запустить GA");
    run_button->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_run_ga));
    toolbar->pack_start(*run_button);

    save_button = Gtk::make_managed<Gtk::Button>("💾 Сохранить результат");
    save_button->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_save_result));
    toolbar->pack_start(*save_button);

    // Разделитель
    main_box->pack_start(*Gtk::make_managed<Gtk::Separator>(), Gtk::PACK_SHRINK);

    // Параметры GA
    params_box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 10);
    main_box->pack_start(*params_box, Gtk::PACK_SHRINK);

    params_box->pack_start(*Gtk::make_managed<Gtk::Label>("<b>Параметры GA:</b>", Gtk::ALIGN_START));

    params_box->pack_start(*Gtk::make_managed<Gtk::Label>("Популяция:"));
    population_size_spin = Gtk::make_managed<Gtk::SpinButton>();
    population_size_spin->set_range(10, 500);
    population_size_spin->set_value(60);
    params_box->pack_start(*population_size_spin);

    params_box->pack_start(*Gtk::make_managed<Gtk::Label>("Поколения:"));
    generations_spin = Gtk::make_managed<Gtk::SpinButton>();
    generations_spin->set_range(10, 1000);
    generations_spin->set_value(100);
    params_box->pack_start(*generations_spin);

    params_box->pack_start(*Gtk::make_managed<Gtk::Label>("Seed:"));
    seed_spin = Gtk::make_managed<Gtk::SpinButton>();
    seed_spin->set_range(0, 999999);
    seed_spin->set_value(42);
    params_box->pack_start(*seed_spin);

    // Статус бар
    status_label = Gtk::make_managed<Gtk::Label>("Готов к работе. Выберите папку с CSV или сгенерируйте данные.");
    status_label->set_halign(Gtk::ALIGN_START);
    main_box->pack_start(*status_label, Gtk::PACK_SHRINK);

    // Прогресс бар
    progress_bar = Gtk::make_managed<Gtk::ProgressBar>();
    progress_bar->set_show_text(true);
    main_box->pack_start(*progress_bar, Gtk::PACK_SHRINK);

    // Таблица результатов
    scrolled = Gtk::make_managed<Gtk::ScrolledWindow>();
    scrolled->set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    main_box->pack_start(*scrolled, Gtk::PACK_EXPAND_WIDGET);

    tree_store = Gtk::TreeStore::create(columns);
    tree_view = Gtk::make_managed<Gtk::TreeView>(tree_store);

    tree_view->append_column("ID", columns.id);
    tree_view->append_column("Преподаватель", columns.teacher);
    tree_view->append_column("Группа(ы)", columns.group);
    tree_view->append_column("Слот", columns.slot);
    tree_view->append_column("Аудитория", columns.room);
    tree_view->append_column("День", columns.day);
    tree_view->append_column("Время", columns.time);

    scrolled->add(*tree_view);
}

void SchedulerWindow::on_generate_template() {
    Gtk::FileChooserDialog dialog("Выберите папку для создания шаблонов", Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER);
    dialog.set_transient_for(*this);
    dialog.add_button("Отмена", Gtk::RESPONSE_CANCEL);
    dialog.add_button("Создать", Gtk::RESPONSE_OK);

    if (dialog.run() == Gtk::RESPONSE_OK) {
        try {
            create_csv_templates(dialog.get_filename());
            status_label->set_text("✅ Шаблоны CSV успешно созданы в выбранной папке.");
        } catch (const std::exception& e) {
            Gtk::MessageDialog err_dialog(*this, "Ошибка", false, Gtk::MESSAGE_ERROR);
            err_dialog.set_secondary_text(e.what());
            err_dialog.run();
        }
    }
}

void SchedulerWindow::create_csv_templates(const std::string& dirname) {
    namespace fs = std::filesystem;
    fs::path dir(dirname);

    struct TemplateFile {
        std::string filename;
        std::string content;
    };

    std::vector<TemplateFile> files = {
        {"Преподаватели.csv",
         "id,Преподаватель,Разрешённые корпуса,Предпочитаемое время\n"
         "1,Иванов И.И.,Главный корпус;Корпус Б,\n"},
        {"Группы.csv",
         "id,Группа,Размер\n"
         "1,ИВТ-101,30\n"},
        {"Аудитории.csv",
         "id,Аудитория,Корпус,Вместимость,Компьютерный класс,Ансамбль\n"
         "1,101,Главный корпус,40,0,Главный корпус\n"},
        {"Нагрузка.csv",
         "id,Преподаватель,Группа,Тип,Пар в неделю,Длительность,Неделя\n"
         "1,Иванов И.И.,ИВТ-101,Лекция,2,2,Обе\n"}
    };

    for (const auto& file : files) {
        fs::path filepath = dir / file.filename;
        std::ofstream out(filepath);
        if (!out.is_open()) {
            throw std::runtime_error("Не удалось создать файл: " + filepath.string());
        }
        out << file.content;
    }
}

void SchedulerWindow::on_open_folder() {
    Gtk::FileChooserDialog dialog("Выберите папку с CSV файлами", Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER);
    dialog.set_transient_for(*this);
    dialog.add_button("Отмена", Gtk::RESPONSE_CANCEL);
    dialog.add_button("Выбрать", Gtk::RESPONSE_OK);

    if (dialog.run() == Gtk::RESPONSE_OK) {
        current_data_dir = dialog.get_filename();
        load_csv_dir(current_data_dir);
    }
}

void SchedulerWindow::load_csv_dir(const std::string& dirname) {
    status_label->set_text("Загрузка данных из CSV...");

    auto data = csv_import::import_from_csv_dir(dirname);

    if (data.success) {
        teachers = std::move(data.teachers);
        groups = std::move(data.groups);
        rooms = std::move(data.rooms);
        lessons = std::move(data.lessons);

        status_label->set_text(
            Glib::ustring::compose("✅ Загружено: %1 преп., %2 групп, %3 ауд., %4 пар",
                teachers.size(), groups.size(), rooms.size(), lessons.size()));

        if (!data.warnings.empty()) {
            Gtk::MessageDialog dialog(*this, "Предупреждения", false, Gtk::MESSAGE_WARNING);
            Glib::ustring msg;
            for (const auto& w : data.warnings) {
                msg += Glib::ustring(w) + "\n";
            }
            dialog.set_secondary_text(msg);
            dialog.run();
        }
    } else {
        Gtk::MessageDialog dialog(*this, "Ошибка загрузки", false, Gtk::MESSAGE_ERROR);
        Glib::ustring msg;
        for (const auto& e : data.errors) {
            msg += Glib::ustring("• ") + Glib::ustring(e) + "\n";
        }
        dialog.set_secondary_text(msg);
        dialog.run();
        status_label->set_text("❌ Ошибка загрузки данных");
    }
}

void SchedulerWindow::on_generate_data() {
    status_label->set_text("Генерация тестовых данных...");

    auto data = generate_data(50, 40, 30, 0.15, 0.25, 0.35, 4, 42);
    teachers = std::move(data.teachers);
    groups = std::move(data.groups);
    rooms = std::move(data.rooms);
    lessons = std::move(data.lessons);
    current_data_dir = "";

    status_label->set_text(
        Glib::ustring::compose("✅ Сгенерировано: %1 преп., %2 групп, %3 ауд., %4 пар",
            teachers.size(), groups.size(), rooms.size(), lessons.size()));
}

void SchedulerWindow::on_run_ga() {
    if (lessons.empty()) {
        Gtk::MessageDialog dialog(*this, "Нет данных", false, Gtk::MESSAGE_WARNING);
        dialog.set_secondary_text("Сначала загрузите папку с CSV или сгенерируйте тестовые данные");
        dialog.run();
        return;
    }

    if (is_running.exchange(true)) {
        Gtk::MessageDialog dialog(*this, "Алгоритм уже работает", false, Gtk::MESSAGE_WARNING);
        dialog.set_secondary_text("Дождитесь завершения текущего вычисления.");
        dialog.run();
        return;
    }

    // Предыдущий поток мог завершиться — освобождаем его ресурсы.
    if (ga_thread.joinable()) ga_thread.join();

    int pop_size = static_cast<int>(population_size_spin->get_value());
    int generations = static_cast<int>(generations_spin->get_value());
    unsigned int seed = static_cast<unsigned int>(seed_spin->get_value());

    status_label->set_text("⏳ Запуск генетического алгоритма... (это может занять время)");
    progress_bar->set_fraction(0.0);
    progress_bar->set_text("Вычисление...");

    // Блокируем интерфейс на время выполнения
    set_sensitive(false);

    // Запускаем анимацию прогресс-бара (пульсацию), так как мы не знаем точный прогресс внутри run_ga
    progress_pulse_conn = Glib::signal_timeout().connect([this]() {
        progress_bar->pulse();
        return true; // Продолжать пульсировать
    }, 100);

    ga_thread = std::thread([this, pop_size, generations, seed]() {
        try {
            // UI заблокирован (set_sensitive(false)), поэтому данные не меняются,
            // пока контекст держит ссылки на них.
            SchedulerContext ctx(teachers, groups, rooms, lessons);
            auto ga_res = run_ga(ctx, pop_size, generations, 4, 0.05, seed, false);

            // Обновление GUI в главном потоке
            Glib::signal_idle().connect_once([this, ga_res]() {
                progress_pulse_conn.disconnect(); // Останавливаем пульсацию
                progress_bar->set_fraction(1.0);
                progress_bar->set_text("Завершено");

                best_schedule = ga_res.best_individual;
                update_results(ga_res);

                set_sensitive(true); // Разблокируем кнопки
                is_running = false;
            });
        } catch (const std::exception& e) {
            Glib::signal_idle().connect_once([this, err_msg = std::string(e.what())]() {
                progress_pulse_conn.disconnect();
                set_sensitive(true);
                is_running = false;
                progress_bar->set_fraction(0.0);
                progress_bar->set_text("Ошибка");
                status_label->set_text("❌ Ошибка во время выполнения GA");

                Gtk::MessageDialog dialog(*this, "Ошибка GA", false, Gtk::MESSAGE_ERROR);
                dialog.set_secondary_text(err_msg);
                dialog.run();
            });
        }
    });
}

void SchedulerWindow::update_results(const GAResult& ga_res) {
    tree_store->clear();
    SchedulerContext ctx(teachers, groups, rooms, lessons);

    for (size_t i = 0; i < best_schedule.size(); ++i) {
        auto row = *(tree_store->append());
        row[columns.id] = static_cast<int>(i);
        row[columns.teacher] = Glib::ustring(teachers[lessons[i].teacher_id].name);

        Glib::ustring groups_str;
        for (int gid : lessons[i].group_ids()) {
            if (!groups_str.empty()) groups_str += ", ";
            groups_str += groups[gid].name;
        }
        row[columns.group] = groups_str;

        int slot = best_schedule[i].slot;
        int room_id = best_schedule[i].room_id;

        row[columns.slot] = slot;
        row[columns.room] = Glib::ustring(rooms[room_id].name);
        row[columns.day] = Glib::ustring(std::string(DAY_NAMES[slot_day(ctx, slot)]));
        row[columns.time] = Glib::ustring::compose("%1 пара", slot_time(ctx, slot) + 1);
    }

    status_label->set_text(
        Glib::ustring::compose("✅ Готово! Score: %1, Конфликтов: %2",
            ga_res.best_score, ga_res.best_stats.conflicts));
}

void SchedulerWindow::on_save_result() {
    if (best_schedule.empty()) {
        Gtk::MessageDialog dialog(*this, "Нет результатов", false, Gtk::MESSAGE_WARNING);
        dialog.set_secondary_text("Сначала запустите алгоритм");
        dialog.run();
        return;
    }

    Gtk::FileChooserDialog dialog("Сохранить результаты", Gtk::FILE_CHOOSER_ACTION_SAVE);
    dialog.set_transient_for(*this);
    dialog.add_button("Отмена", Gtk::RESPONSE_CANCEL);
    dialog.add_button("Сохранить", Gtk::RESPONSE_OK);
    dialog.set_current_name("schedule_result.csv");

    if (dialog.run() == Gtk::RESPONSE_OK) {
        save_to_csv(dialog.get_filename());
    }
}

void SchedulerWindow::save_to_csv(const std::string& filename) {
    std::ofstream file(filename);
    if (!file.is_open()) {
        Gtk::MessageDialog dialog(*this, "Ошибка", false, Gtk::MESSAGE_ERROR);
        dialog.set_secondary_text("Не удалось открыть файл для записи: " + filename);
        dialog.run();
        return;
    }

    SchedulerContext ctx(teachers, groups, rooms, lessons);

    file << "ID,Преподаватель,Группа,День,Время(пара),Аудитория,Корпус\n";

    for (size_t i = 0; i < best_schedule.size(); ++i) {
        int slot = best_schedule[i].slot;
        int room_id = best_schedule[i].room_id;
        const auto& lesson = lessons[i];
        const auto& room = rooms[room_id];

        file << i << ","
             << teachers[lesson.teacher_id].name << ","
             << groups[lesson.group_id].name << ","
             << DAY_NAMES[slot_day(ctx, slot)] << ","
             << (slot_time(ctx, slot) + 1) << ","
             << room.name << ","
             << room.building_name << "\n";
    }

    status_label->set_text("✅ Результаты сохранены: " + Glib::ustring(filename));
}
