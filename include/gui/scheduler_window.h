#pragma once

#include <gtkmm.h>
#include <string>
#include <vector>
#include <thread>
#include <atomic>
#include <filesystem>

// Предполагается, что эти заголовки содержат определения Teacher, Group, Room, Lesson,
// Individual, SchedulerContext, GAResult, DAY_NAMES, slot_day, slot_time и т.д.
#include "scheduler_ga.h"
#include "csv_import.h"

class SchedulerWindow : public Gtk::ApplicationWindow {
public:
    explicit SchedulerWindow(const Glib::RefPtr<Gtk::Application>& app);
    ~SchedulerWindow() override;

private:
    // --- UI Компоненты ---
    Gtk::Box* main_box;
    Gtk::Box* toolbar;
    Gtk::Button* btn_open;
    Gtk::Button* btn_generate;
    Gtk::Button* btn_run;
    Gtk::Button* btn_save;
    Gtk::Button* btn_template; // Новая кнопка для создания шаблона

    Gtk::Box* params_box;
    Gtk::SpinButton* spin_pop;
    Gtk::SpinButton* spin_gen;
    Gtk::SpinButton* spin_seed;

    Gtk::Label* status_label;
    Gtk::ProgressBar* progress_bar;

    Gtk::ScrolledWindow* scrolled;
    Gtk::TreeView* tree_view;
    Glib::RefPtr<Gtk::TreeStore> tree_store;

    // --- Модель данных для TreeView ---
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
    } columns;

    // --- Данные предметной области ---
    std::vector<Teacher> teachers;
    std::vector<Group> groups;
    std::vector<Room> rooms;
    std::vector<Lesson> lessons;
    Individual best_schedule;
    std::string current_data_dir;

    // --- Состояние ---
    std::atomic<bool> is_running{false};
    sigc::connection progress_pulse_conn; // Для анимации прогресс-бара

    // --- Методы ---
    void setup_ui();

    // Обработчики событий
    void on_open_folder();
    void on_generate_template(); // НОВОЕ: Генерация шаблонов CSV
    void on_generate_data();
    void on_run_ga();
    void on_save_result();

    // Вспомогательные методы
    void load_csv_dir(const std::string& dirname);
    void update_results(const GAResult& ga_res);
    void save_to_csv(const std::string& filename);
    void create_csv_templates(const std::string& dirname);
};
