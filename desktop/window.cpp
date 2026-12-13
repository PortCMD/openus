#include "window.hpp"
#include "backend_process.hpp"
#include "native.hpp"
#include <atomic>
#include <chrono>
#include <thread>
#include <webview/webview.h>

namespace openus {
int run_desktop(const std::filesystem::path &executable, int port) {
    BackendProcess backend(executable, port);
    std::atomic<bool> closing{false};
    prepare_native_application();
    webview::webview window(false, nullptr);
    window.set_title("Openus");
    window.set_size(640, 420, WEBVIEW_HINT_MIN);
    window.set_size(1100, 740, WEBVIEW_HINT_NONE);
    configure_native_window(window.window().value(), window.browser_controller().value(),
                            backend.url());
    window.navigate(backend.url() + "/");
    std::thread monitor([&] {
        while (!closing) {
            if (!backend.running()) {
                window.dispatch([&] {
                    if (closing)
                        return;
                    show_app_error("Локальный сервер завершился. Запустите Openus снова.");
                    window.terminate();
                });
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    });
    window.run();
    closing = true;
    monitor.join();
    return 0;
}
} // namespace openus
