#pragma once
#include <string>

namespace openus {
void prepare_native_application();
void configure_native_window(void *window, void *browser, const std::string &origin);
void show_app_error(const std::string &message);
} // namespace openus
