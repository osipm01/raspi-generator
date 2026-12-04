#pragma once

#include <gtkmm.h>
#include <string>
#include <vector>
#include <atomic>
#include <thread>
#include <filesystem>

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
    Gtk::Button* open_button;
    Gtk::Button* generate_button;
    Gtk::Button* run_button;
    Gtk::Button* save_button;
    Gtk::Button* template_button;

    Gtk::Box* params_box;
    Gtk::SpinButton* population_size_spin;
    Gtk::SpinButton* generations_spin;
    Gtk::SpinButton* seed_spin;

    Gtk::Label* status_label;
    Gtk::ProgressBar* progress_bar;

    Gtk::ScrolledWindow* scrolled;
    Gtk::TreeView* tree_view;
    Glib::RefPtr<Gtk::TreeStore> tree_store;

    // --- Модель данных для TreeView ---
    class ModelColumns : public Gtk::TreeModel::ColumnRecord {
    public:
        ModelColumns() {
            add(id);
            add(teacher);
            add(group);
            add(slot);
            add(room);
            add(day);
            add(time);
        }
        Gtk::TreeModelColumn<int> id;
        Gtk::TreeModelColumn<Glib::ustring> teacher;
        Gtk::TreeModelColumn<Glib::ustring> group;
        Gtk::TreeModelColumn<int> slot;
        Gtk::TreeModelColumn<Glib::ustring> room;
        Gtk::TreeModelColumn<Glib::ustring> day;
        Gtk::TreeModelColumn<Glib::ustring> time;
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
    std::thread ga_thread;
    sigc::connection progress_pulse_conn;

    // --- Методы ---
    void setup_ui();

    // Обработчики событий
    void on_open_folder();
    void on_generate_template();
    void on_generate_data();
    void on_run_ga();
    void on_save_result();

    // Вспомогательные методы
    void load_csv_dir(const std::string& dirname);
    void update_results(const GAResult& ga_res);
    void save_to_csv(const std::string& filename);
    void create_csv_templates(const std::string& dirname);
};
