#include "native.hpp"
#include "paths.hpp"
#include <gtk/gtk.h>
#include <webkit2/webkit2.h>
#include <vector>

namespace openus {
namespace {
bool allowed_url(const char *url, const std::string &origin) {
    if (!url)
        return false;
    const std::string value(url);
    return value == "about:blank" || value == origin || value.rfind(origin + "/", 0) == 0 ||
           value.rfind("blob:" + origin + "/", 0) == 0;
}

gboolean choose_download(WebKitDownload *download, const gchar *suggested, GtkWindow *parent) {
    auto *dialog = gtk_file_chooser_native_new(
        "Сохранить файл", parent, GTK_FILE_CHOOSER_ACTION_SAVE, "Сохранить", "Отмена");
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(dialog), TRUE);
    gchar *basename = g_path_get_basename(suggested && *suggested ? suggested : "download");
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), basename);
    g_free(basename);
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        gchar *filename = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        gchar *destination = filename ? g_filename_to_uri(filename, nullptr, nullptr) : nullptr;
        if (destination)
            webkit_download_set_allow_overwrite(download, TRUE);
        if (destination)
            webkit_download_set_destination(download, destination);
        else
            webkit_download_cancel(download);
        g_free(destination);
        g_free(filename);
    } else
        webkit_download_cancel(download);
    g_object_unref(dialog);
    return TRUE;
}

gboolean choose_upload(WebKitWebView *, WebKitFileChooserRequest *request, GtkWindow *parent) {
    auto *dialog = gtk_file_chooser_native_new(
        "Выбрать файл", parent, GTK_FILE_CHOOSER_ACTION_OPEN, "Открыть", "Отмена");
    gtk_file_chooser_set_select_multiple(GTK_FILE_CHOOSER(dialog),
                                         webkit_file_chooser_request_get_select_multiple(request));
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        GSList *files = gtk_file_chooser_get_filenames(GTK_FILE_CHOOSER(dialog));
        std::vector<const gchar *> filenames;
        for (auto *file = files; file; file = file->next)
            filenames.push_back(static_cast<const gchar *>(file->data));
        if (!filenames.empty()) {
            filenames.push_back(nullptr);
            webkit_file_chooser_request_select_files(request, filenames.data());
        } else
            webkit_file_chooser_request_cancel(request);
        g_slist_free_full(files, g_free);
    } else
        webkit_file_chooser_request_cancel(request);
    g_object_unref(dialog);
    return TRUE;
}
} // namespace

void prepare_native_application() {
    const auto *app_id = g_getenv("FLATPAK_ID");
    g_set_prgname(app_id ? app_id : "openus");
    if (app_id)
        gdk_set_program_class(app_id);
    g_set_application_name("Openus");
}

void configure_native_window(void *native_window, void *browser, const std::string &origin) {
    auto *window = GTK_WINDOW(native_window);
    auto *webview = WEBKIT_WEB_VIEW(browser);
    gtk_window_set_position(window, GTK_WIN_POS_CENTER);
    const auto *app_id = g_getenv("FLATPAK_ID");
    gtk_window_set_icon_name(window, app_id ? app_id : "utilities-terminal");
    const auto icon = app_icon_path();
    if (!icon.empty())
        gtk_window_set_icon_from_file(window, icon.c_str(), nullptr);
    g_signal_connect_object(webview, "run-file-chooser", G_CALLBACK(choose_upload), window,
                            static_cast<GConnectFlags>(0));
    auto *allowed_origin = new std::string(origin);
    auto policy = +[](WebKitWebView *, WebKitPolicyDecision *decision,
                      WebKitPolicyDecisionType type, gpointer data) -> gboolean {
        auto &origin = *static_cast<std::string *>(data);
        if (type == WEBKIT_POLICY_DECISION_TYPE_NAVIGATION_ACTION ||
            type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
            auto *action = webkit_navigation_policy_decision_get_navigation_action(
                WEBKIT_NAVIGATION_POLICY_DECISION(decision));
            auto *request = webkit_navigation_action_get_request(action);
            if (!allowed_url(webkit_uri_request_get_uri(request), origin) ||
                type == WEBKIT_POLICY_DECISION_TYPE_NEW_WINDOW_ACTION) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
        } else if (type == WEBKIT_POLICY_DECISION_TYPE_RESPONSE) {
            auto *response = WEBKIT_RESPONSE_POLICY_DECISION(decision);
            if (!allowed_url(webkit_uri_response_get_uri(
                                 webkit_response_policy_decision_get_response(response)),
                             origin)) {
                webkit_policy_decision_ignore(decision);
                return TRUE;
            }
            if (!webkit_response_policy_decision_is_mime_type_supported(response)) {
                webkit_policy_decision_download(decision);
                return TRUE;
            }
        }
        return FALSE;
    };
    g_signal_connect_data(
        webview, "decide-policy", G_CALLBACK(policy), allowed_origin,
        +[](gpointer data, GClosure *) { delete static_cast<std::string *>(data); },
        static_cast<GConnectFlags>(0));
    auto download_started = +[](WebKitWebContext *, WebKitDownload *download, GtkWindow *parent) {
        g_signal_connect_object(download, "decide-destination", G_CALLBACK(choose_download), parent,
                                static_cast<GConnectFlags>(0));
    };
    g_signal_connect_object(webkit_web_view_get_context(webview), "download-started",
                            G_CALLBACK(download_started), window, static_cast<GConnectFlags>(0));
}

void show_app_error(const std::string &message) {
    if (!gtk_init_check(nullptr, nullptr))
        return;
    auto *dialog = gtk_message_dialog_new(nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR,
                                          GTK_BUTTONS_CLOSE, "%s", message.c_str());
    gtk_window_set_title(GTK_WINDOW(dialog), "Openus");
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}
} // namespace openus
