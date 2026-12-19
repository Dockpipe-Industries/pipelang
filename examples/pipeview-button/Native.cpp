#include "Model.hpp"

#include <gtk/gtk.h>
#include <iostream>
#include <string_view>

namespace {
using button_example::Settings;

struct WindowState {
    Settings settings;
    bool dark;
    int status = 0;
};

gboolean draw(GtkWidget *button, cairo_t *context, gpointer data)
{
    const auto &state = *static_cast<WindowState *>(data);
    const auto width = gtk_widget_get_allocated_width(button);
    const auto height = gtk_widget_get_allocated_height(button);

    GdkRGBA background;
    GdkRGBA foreground;
    gdk_rgba_parse(&background, state.dark ? "#a8ceff" : "#174ea6");
    gdk_rgba_parse(&foreground, state.dark ? "#162338" : "#ffffff");
    gdk_cairo_set_source_rgba(context, &background);
    cairo_paint(context);

    gdk_cairo_set_source_rgba(context, &foreground);
    if (gtk_widget_has_focus(button)) {
        cairo_set_line_width(context, 3);
        cairo_rectangle(context, 4.5, 4.5, width - 9, height - 9);
        cairo_stroke(context);
    }

    cairo_select_font_face(context, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(context, 18);
    cairo_text_extents_t bounds;
    const char *label = gtk_button_get_label(GTK_BUTTON(button));
    cairo_text_extents(context, label, &bounds);
    cairo_move_to(context, (width - bounds.width) / 2 - bounds.x_bearing,
        (height - bounds.height) / 2 - bounds.y_bearing);
    cairo_show_text(context, label);
    return TRUE;
}

void activate(GtkButton *button, gpointer data)
{
    auto &state = *static_cast<WindowState *>(data);
    const auto result = state.settings.Save();
    if (!result.is_success()) {
        state.status = result.is_cancelled() ? 3 : 1;
        gtk_main_quit();
        return;
    }

    const auto title = "Saves: " + std::to_string(state.settings.snapshot().Saves);
    gtk_window_set_title(GTK_WINDOW(gtk_widget_get_toplevel(GTK_WIDGET(button))), title.c_str());
    std::cout << title << std::endl;
}
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    const std::string_view theme(argv[1]);
    if (theme != "light" && theme != "dark")
        return 2;

    gtk_init(nullptr, nullptr);
    WindowState state{Settings{}, theme == "dark"};
    auto *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Saves: 0");
    gtk_container_set_border_width(GTK_CONTAINER(window), 16);

    auto *button = gtk_button_new_with_label(std::string(Settings::Label).c_str());
    gtk_widget_set_name(button, std::string(Settings::ControlId).c_str());
    gtk_widget_set_size_request(button, 160, 56);
    gtk_container_add(GTK_CONTAINER(window), button);

    auto *accessible = gtk_widget_get_accessible(button);
    if (atk_object_get_role(accessible) != ATK_ROLE_PUSH_BUTTON ||
        g_strcmp0(atk_object_get_name(accessible), gtk_button_get_label(GTK_BUTTON(button))) != 0)
        return 1;

    g_signal_connect(button, "draw", G_CALLBACK(draw), &state);
    g_signal_connect(button, "clicked", G_CALLBACK(activate), &state);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), nullptr);
    gtk_widget_show_all(window);
    gtk_window_set_focus(GTK_WINDOW(window), nullptr);
    gtk_main();
    return state.status;
}
