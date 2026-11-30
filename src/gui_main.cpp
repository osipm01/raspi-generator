#include <gtkmm.h>
#include "scheduler_ga.h"
#include "csv_import.h"
#include <thread>
#include <fstream>

class SchedulerWindow : public Gtk::Window {
public:
    SchedulerWindow() {
        set_title("Составитель расписания (C++17)");
        set_default_size(900, 600);

        // Главный контейнер
        auto* main_box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_VERTICAL, 10);
        add(*main_box);

        // Верхняя панель с кнопками
        auto* toolbar = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 5);
        main_box->pack_start(*toolbar, Gtk::PACK_SHRINK);

        auto btn_open = Gtk::make_managed<Gtk::Button>("📂 Открыть папку с CSV");
        btn_open->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_open_folder));
        toolbar->pack_start(*btn_open);

        auto btn_generate = Gtk::make_managed<Gtk::Button>("🎲 Сгенерировать данные");
        btn_generate->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_generate_data));
        toolbar->pack_start(*btn_generate);

        auto btn_run = Gtk::make_managed<Gtk::Button>("▶️ Запустить GA");
        btn_run->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_run_ga));
        toolbar->pack_start(*btn_run);

        auto btn_save = Gtk::make_managed<Gtk::Button>("💾 Сохранить результат");
        btn_save->signal_clicked().connect(sigc::mem_fun(*this, &SchedulerWindow::on_save_result));
        toolbar->pack_start(*btn_save);

        // Параметры GA
        auto* params_box = Gtk::make_managed<Gtk::Box>(Gtk::ORIENTATION_HORIZONTAL, 10);
        main_box->pack_start(*params_box, Gtk::PACK_SHRINK);

        params_box->pack_start(*Gtk::make_managed<Gtk::Label>("Популяция:"));
        spin_pop = Gtk::make_managed<Gtk::SpinButton>();
        spin_pop->set_range(10, 500);
        spin_pop->set_value(60);
        params_box->pack_start(*spin_pop);

        params_box->pack_start(*Gtk::make_managed<Gtk::Label>("Поколения:"));
        spin_gen = Gtk::make_managed<Gtk::SpinButton>();
        spin_gen->set_range(10, 1000);
        spin_gen->set_value(100);
        params_box->pack_start(*spin_gen);

        params_box->pack_start(*Gtk::make_managed<Gtk::Label>("Seed:"));
        spin_seed = Gtk::make_managed<Gtk::SpinButton>();
        spin_seed->set_range(0, 999999);
        spin_seed->set_value(42);
        params_box->pack_start(*spin_seed);

        // Статус бар
        status_label = Gtk::make_managed<Gtk::Label>("Готов к работе. Выберите папку с CSV или сгенерируйте данные.");
        main_box->pack_start(*status_label, Gtk::PACK_SHRINK);

        // Прогресс бар
        progress_bar = Gtk::make_managed<Gtk::ProgressBar>();
        progress_bar->set_show_text(true);
        main_box->pack_start(*progress_bar, Gtk::PACK_SHRINK);

        // Таблица результатов
        auto scrolled = Gtk::make_managed<Gtk::ScrolledWindow>();
        scrolled->set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
        main_box->pack_start(*scrolled, Gtk::PACK_EXPAND_WIDGET);

        tree_store = Gtk::TreeStore::create(columns);
        tree_view = Gtk::make_managed<Gtk::TreeView>(tree_store);

        tree_view->append_column("ID", columns.col_id);
        tree_view->append_column("Преподаватель", columns.col_teacher);
        tree_view->append_column("Группа(ы)", columns.col_group);
        tree_view->append_column("Слот", columns.col_slot);
        tree_view->append_column("Аудитория", columns.col_room);
        tree_view->append_column("День", columns.col_day);
        tree_view->append_column("Время", columns.col_time);

        scrolled->add(*tree_view);

        show_all_children();
    }

private:
    class ModelColumns : public Gtk::TreeModel::ColumnRecord {
    public:
        ModelColumns() {
            add(col_id);
            add(col_teacher);
            add(col_group);
            add(col_slot);
            add(col_room);
            add(col_day);
            add(col_time);
        }
        Gtk::TreeModelColumn<int> col_id;
        Gtk::TreeModelColumn<Glib::ustring> col_teacher;
        Gtk::TreeModelColumn<Glib::ustring> col_group;
        Gtk::TreeModelColumn<int> col_slot;
        Gtk::TreeModelColumn<Glib::ustring> col_room;
        Gtk::TreeModelColumn<Glib::ustring> col_day;
        Gtk::TreeModelColumn<Glib::ustring> col_time;
    };

    ModelColumns columns;
    Glib::RefPtr<Gtk::TreeStore> tree_store;
    Gtk::TreeView* tree_view;
    Gtk::Label* status_label;
    Gtk::ProgressBar* progress_bar;
    Gtk::SpinButton* spin_pop;
    Gtk::SpinButton* spin_gen;
    Gtk::SpinButton* spin_seed;

    std::vector<Teacher> teachers;
    std::vector<Group> groups;
    std::vector<Room> rooms;
    std::vector<Lesson> lessons;
    Individual best_schedule;
    std::string current_data_dir;

    void on_open_folder() {
        Gtk::FileChooserDialog dialog("Выберите папку с CSV файлами", Gtk::FILE_CHOOSER_ACTION_SELECT_FOLDER);
        dialog.set_transient_for(*this);
        dialog.add_button("Отмена", Gtk::RESPONSE_CANCEL);
        dialog.add_button("Выбрать", Gtk::RESPONSE_OK);

        int result = dialog.run();
        if (result == Gtk::RESPONSE_OK) {
            current_data_dir = dialog.get_filename();
            load_csv_dir(current_data_dir);
        }
    }

    void load_csv_dir(const std::string& dirname) {
        status_label->set_text("Загрузка данных из CSV...");

        auto data = import_from_csv_dir(dirname);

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
            status_label->set_text("Ошибка загрузки данных");
        }
    }

    void on_generate_data() {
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

    void on_run_ga() {
        if (lessons.empty()) {
            Gtk::MessageDialog dialog(*this, "Нет данных", false, Gtk::MESSAGE_WARNING);
            dialog.set_secondary_text("Сначала загрузите папку с CSV или сгенерируйте тестовые данные");
            dialog.run();
            return;
        }

        int pop_size = static_cast<int>(spin_pop->get_value());
        int generations = static_cast<int>(spin_gen->get_value());
        unsigned int seed = static_cast<unsigned int>(spin_seed->get_value());

        status_label->set_text("Запуск генетического алгоритма... (это может занять время)");
        progress_bar->set_fraction(0.0);
        progress_bar->set_text("Вычисление...");

        // Блокируем кнопки на время выполнения
        set_sensitive(false);

        std::thread([this, pop_size, generations, seed]() {
            SchedulerContext ctx(teachers, groups, rooms, lessons);
            auto ga_res = run_ga(ctx, pop_size, generations, 4, 0.05, seed, false);

            best_schedule = ga_res.best_individual;

            // Обновление GUI в главном потоке
            Glib::signal_idle().connect_once([this, ga_res]() {
                update_results(ga_res);
                set_sensitive(true); // Разблокируем кнопки
            });

        }).detach();
    }

    void update_results(const GAResult& ga_res) {
        tree_store->clear();

        for (size_t i = 0; i < best_schedule.size(); ++i) {
            auto row = *(tree_store->append());
            row[columns.col_id] = static_cast<int>(i);
            row[columns.col_teacher] = Glib::ustring(teachers[lessons[i].teacher_id].name);

            Glib::ustring groups_str;
            for (int gid : lessons[i].get_group_ids()) {
                if (!groups_str.empty()) groups_str += ", ";
                groups_str += groups[gid].name;
            }
            row[columns.col_group] = groups_str;

            int slot = best_schedule[i].first;
            int room_id = best_schedule[i].second;

            row[columns.col_slot] = slot;
            row[columns.col_room] = Glib::ustring(rooms[room_id].name);
            row[columns.col_day] = Glib::ustring(std::string(DAY_NAMES[slot_day(slot)]));
            row[columns.col_time] = Glib::ustring::compose("%1 пара", slot_time(slot) + 1);
        }

        status_label->set_text(
            Glib::ustring::compose("✅ Готово! Score: %1, Конфликтов: %2",
                ga_res.best_score, ga_res.best_stats.conflicts));
        progress_bar->set_fraction(1.0);
        progress_bar->set_text("Завершено");
    }

    void on_save_result() {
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

        int result = dialog.run();
        if (result == Gtk::RESPONSE_OK) {
            std::string filename = dialog.get_filename();
            save_to_csv(filename);
        }
    }

    void save_to_csv(const std::string& filename) {
        std::ofstream file(filename);
        if (!file.is_open()) {
            Gtk::MessageDialog dialog(*this, "Ошибка", false, Gtk::MESSAGE_ERROR);
            dialog.set_secondary_text("Не удалось открыть файл для записи");
            dialog.run();
            return;
        }

        file << "ID,Преподаватель,Группа,День,Время(пара),Аудитория,Корпус\n";

        for (size_t i = 0; i < best_schedule.size(); ++i) {
            int slot = best_schedule[i].first;
            int room_id = best_schedule[i].second;
            const auto& lesson = lessons[i];
            const auto& room = rooms[room_id];

            file << i << ","
                 << teachers[lesson.teacher_id].name << ","
                 << groups[lesson.group_id].name << ","
                 << DAY_NAMES[slot_day(slot)] << ","
                 << (slot_time(slot) + 1) << ","
                 << room.name << ","
                 << room.building_name << "\n";
        }

        status_label->set_text("Результаты сохранены: " + Glib::ustring(filename));
    }
};

int main(int argc, char* argv[]) {
    auto app = Gtk::Application::create(argc, argv, "org.rasp.scheduler");

    SchedulerWindow window;
    return app->run(window);
}
