#include <gtkmm.h>
#include "gui/scheduler_window.h"

int main(int argc, char* argv[]) {
    auto app = Gtk::Application::create(argc, argv, "org.rasp.scheduler");

    SchedulerWindow window(app);

    // Показываем окно и запускаем цикл событий
    return app->run(window);
}
