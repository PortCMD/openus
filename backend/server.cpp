#include "server.hpp"
#include "profile_store.hpp"
#include "session_store.hpp"
#include <algorithm>
#include <crow.h>
#include <csignal>
#include <fstream>
#include <iostream>
#include <poll.h>

namespace openus {
namespace {
std::string dump(const json &value) {
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}
crow::response response(int status, const json &body) {
    crow::response result(status, dump(body));
    result.set_header("Content-Type", "application/json; charset=utf-8");
    return result;
}
bool valid_origin(const crow::request &req, int listen_port) {
    auto host = req.get_header_value("Host");
    bool local = host == "127.0.0.1:" + std::to_string(listen_port) ||
                 host == "localhost:" + std::to_string(listen_port);
    auto origin = req.get_header_value("Origin");
    return local && (origin.empty() || origin == "http://" + host);
}
struct Security {
    std::shared_ptr<std::atomic<int>> port = std::make_shared<std::atomic<int>>(8317);
    std::string token;
    struct context {};
    void before_handle(crow::request &req, crow::response &res, context &) {
        if (!valid_origin(req, port->load())) {
            res.code = 403;
            res.end();
            return;
        }
        if (req.url.rfind("/api/", 0) == 0 && req.url != "/api/bootstrap" &&
            req.url != "/api/health" && req.get_header_value("X-Openus-Token") != token) {
            res.code = 403;
            res.end();
        }
    }
    void after_handle(crow::request &, crow::response &res, context &) {
        res.set_header("Cache-Control", "no-store");
        res.set_header("X-Content-Type-Options", "nosniff");
        res.set_header("Referrer-Policy", "no-referrer");
        res.set_header(
            "Content-Security-Policy",
            "default-src 'self'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src "
            "'self' data:; connect-src 'self' ws://127.0.0.1:* ws://localhost:*; object-src "
            "'none'; base-uri 'none'; frame-ancestors 'none'");
    }
};
void validate_config(json &config) {
    for (const auto *key : {"host", "username"}) {
        auto text = config.at(key).get<std::string>();
        if (text.empty() || text.size() > 255 ||
            text.find_first_of("\r\n\t ") != std::string::npos ||
            text.find('\0') != std::string::npos)
            throw std::runtime_error("Некорректное поле: " + std::string(key));
    }
    int port = config.value("port", 22);
    if (port < 1 || port > 65535)
        throw std::runtime_error("Порт должен быть от 1 до 65535");
    auto kind = config.at("kind").get<std::string>();
    if (kind != "ssh" && kind != "sftp")
        throw std::runtime_error("Неизвестный тип соединения");
    auto auth = config.value("auth", "password");
    if (auth != "key" && auth != "password")
        throw std::runtime_error("Неизвестный способ авторизации");
    if (auth == "key") {
        const auto key = config.at("privateKey").get<std::string>();
        if (key.empty() || key.size() > 128 * 1024)
            throw std::runtime_error("Выберите приватный ключ (до 128 КБ)");
        config["passphrase"] = config.value("passphrase", "");
    } else
        config["password"] = config.value("password", "");
    config["cols"] = std::clamp(config.value("cols", 100), 2, 600);
    config["rows"] = std::clamp(config.value("rows", 30), 1, 300);
}
} // namespace

void run_server(const ServerOptions &options) {
    const auto api_token = random_id();
    const auto ui = std::filesystem::canonical(options.ui_directory);
    auto profiles = std::make_shared<ProfileStore>(options.data_directory);
    auto known = std::make_shared<KnownHosts>(options.data_directory / "known_hosts.json");
    SessionStore sessions;
    crow::App<Security> app;
    app.get_middleware<Security>().port->store(options.port);
    app.get_middleware<Security>().token = api_token;
    CROW_ROUTE(app,
               "/api/health")([] { return response(200, {{"ok", true}, {"version", "0.1.0"}}); });
    CROW_ROUTE(app, "/api/bootstrap")([&] { return response(200, {{"token", api_token}}); });
    CROW_ROUTE(app, "/api/profiles").methods(crow::HTTPMethod::GET)([&] {
        return response(200, {{"profiles", profiles->list()}});
    });
    auto profile_action = [&](auto action) {
        try {
            return response(200, action());
        } catch (const ProfileNotFound &error) {
            return response(404, {{"error", error.what()}});
        } catch (const SecretStoreError &error) {
            return response(503, {{"error", error.what()}});
        } catch (const std::exception &error) {
            return response(400, {{"error", error.what()}});
        }
    };
    CROW_ROUTE(app, "/api/profiles")
        .methods(crow::HTTPMethod::POST)([&](const crow::request &request) {
            if (request.body.size() > 160 * 1024)
                return response(413, {{"error", "Слишком большой профиль"}});
            return profile_action([&] { return profiles->save(json::parse(request.body)); });
        });
    CROW_ROUTE(app, "/api/profiles/import")
        .methods(crow::HTTPMethod::POST)([&](const crow::request &request) {
            if (request.body.size() > 1024 * 1024)
                return response(413, {{"error", "Слишком много профилей"}});
            return profile_action([&] {
                profiles->import_profiles(json::parse(request.body));
                return json{{"profiles", profiles->list()}};
            });
        });
    CROW_ROUTE(app, "/api/profiles/<string>")
        .methods(crow::HTTPMethod::GET,
                 crow::HTTPMethod::DELETE)([&](const crow::request &request, std::string id) {
            return profile_action([&] {
                if (request.method == crow::HTTPMethod::DELETE) {
                    profiles->remove(id);
                    return json{{"ok", true}};
                }
                return profiles->get(id);
            });
        });
    CROW_ROUTE(app, "/api/profiles/<string>/credentials")
        .methods(crow::HTTPMethod::POST)([&](const crow::request &request, std::string id) {
            if (request.body.size() > 150 * 1024)
                return response(413, {{"error", "Слишком большой ключ"}});
            return profile_action(
                [&] { return profiles->save_credentials(id, json::parse(request.body)); });
        });
    CROW_ROUTE(app, "/api/sessions").methods(crow::HTTPMethod::POST)([&](const crow::request &req) {
        try {
            if (req.body.size() > 160 * 1024)
                return response(413, {{"error", "Слишком большой запрос"}});
            auto input = json::parse(req.body);
            auto config = input;
            if (input.contains("profileId")) {
                config = profiles->session_config(input.at("profileId"));
                config["kind"] = input.at("kind");
                config["cols"] = input.value("cols", 100);
                config["rows"] = input.value("rows", 30);
            }
            validate_config(config);
            return response(201, {{"id", sessions.add(std::move(config))}});
        } catch (const CredentialsRequired &error) {
            return response(409, {{"error", error.what()}, {"code", "credentials_required"}});
        } catch (const SecretStoreError &error) {
            return response(503, {{"error", error.what()}});
        } catch (const std::exception &e) {
            return response(400, {{"error", e.what()}});
        }
    });
    CROW_ROUTE(app, "/api/sessions/<string>")
        .methods(crow::HTTPMethod::DELETE)([&](std::string id) {
            sessions.remove(id);
            return response(200, {{"ok", true}});
        });
    CROW_ROUTE(app, "/api/sftp/<string>")
        .methods(crow::HTTPMethod::POST,
                 crow::HTTPMethod::PUT)([&](const crow::request &req, std::string id) {
            try {
                auto session = sessions.get(id);
                if (!session || session->kind != "sftp" || !session->ready || session->stopped)
                    return response(410, {{"error", "SFTP-сессия закрыта"}});
                if (req.body.size() > 256 * 1024)
                    return response(413, {{"error", "Превышен размер части файла"}});
                json args;
                std::string bytes;
                if (req.method == crow::HTTPMethod::PUT) {
                    args = json::parse(req.get_header_value("X-Openus-Args"));
                    bytes = req.body;
                    if (args.value("op", "") != "upload-write")
                        return response(400, {{"error", "Некорректная операция"}});
                } else
                    args = json::parse(req.body);
                auto promise = std::make_shared<std::promise<openus::Reply>>();
                auto future = promise->get_future();
                session->enqueue({std::move(args), std::move(bytes), promise});
                if (future.wait_for(std::chrono::seconds(25)) != std::future_status::ready)
                    return response(504, {{"error", "Сервер не ответил вовремя"}});
                auto result = future.get();
                if (!result.binary)
                    return response(result.status, result.body);
                crow::response binary(result.status, std::move(result.bytes));
                binary.set_header("Content-Type", "application/octet-stream");
                return binary;
            } catch (const std::exception &e) {
                return response(400, {{"error", e.what()}});
            }
        });
    CROW_WEBSOCKET_ROUTE(app, "/ws/<string>")
        .onaccept([&](const crow::request &req, void **userdata) {
            const char *token = req.url_params.get("token");
            if (!valid_origin(req, app.port()) || !token || token != api_token)
                return false;
            auto session = sessions.get(req.url.substr(4));
            if (!session || session->stopped || session->attached.exchange(true))
                return false;
            *userdata = new std::shared_ptr<openus::Session>(session);
            return true;
        })
        .onopen([&](crow::websocket::connection &conn) {
            auto session = *static_cast<std::shared_ptr<openus::Session> *>(conn.userdata());
            session->start(known, profiles);
        })
        .onmessage([](crow::websocket::connection &conn, const std::string &message, bool binary) {
            auto session = *static_cast<std::shared_ptr<openus::Session> *>(conn.userdata());
            try {
                if (binary || message.size() > 128 * 1024)
                    throw std::runtime_error("Некорректное сообщение");
                auto data = json::parse(message);
                auto type = data.at("type").get<std::string>();
                if (type == "input")
                    session->enqueue(
                        {{{"op", "input"}}, data.at("data").get<std::string>(), nullptr});
                else if (type == "resize") {
                    int cols = data.at("cols").get<int>(), rows = data.at("rows").get<int>();
                    if (cols < 2 || cols > 600 || rows < 1 || rows > 300)
                        throw std::runtime_error("Некорректный размер терминала");
                    session->enqueue(
                        {{{"op", "resize"}, {"cols", cols}, {"rows", rows}}, {}, nullptr});
                } else if (type == "trust")
                    session->accept_key(data.at("fingerprint").get<std::string>());
                else if (type != "poll")
                    throw std::runtime_error("Неизвестное сообщение");
            } catch (const std::exception &e) {
                conn.send_text(dump({{"type", "warning"}, {"message", e.what()}}));
            }
            // All websocket sends occur on Crow's connection thread. SSH workers only queue events.
            for (auto &event : session->drain())
                conn.send_text(dump(event));
        })
        .onclose([&](crow::websocket::connection &conn, const std::string &) {
            auto *holder = static_cast<std::shared_ptr<openus::Session> *>(conn.userdata());
            if (holder) {
                conn.userdata(nullptr);
                sessions.remove((*holder)->id);
                delete holder;
            }
        });
    auto serve = [&](const std::string &name) {
        try {
            auto path = std::filesystem::canonical(ui / name);
            auto relative = path.lexically_relative(ui);
            if (relative.empty() || *relative.begin() == ".." ||
                !std::filesystem::is_regular_file(path))
                return crow::response(404);
            auto ext = path.extension().string();
            static const std::unordered_map<std::string, std::string> mime = {
                {".html", "text/html; charset=utf-8"},
                {".js", "text/javascript; charset=utf-8"},
                {".css", "text/css; charset=utf-8"},
                {".woff2", "font/woff2"},
                {".png", "image/png"},
                {".svg", "image/svg+xml"}};
            auto type = mime.find(ext);
            if (type == mime.end())
                return crow::response(404);
            std::ifstream input(path, std::ios::binary);
            std::string body((std::istreambuf_iterator<char>(input)),
                             std::istreambuf_iterator<char>());
            crow::response result(200, std::move(body));
            result.set_header("Content-Type", type->second);
            return result;
        } catch (...) {
            return crow::response(404);
        }
    };
    CROW_ROUTE(app, "/")([&] { return serve("index.html"); });
    CROW_ROUTE(app, "/<path>")([&](std::string path) { return serve(path); });
    app.loglevel(crow::LogLevel::Warning);
    bool started = false;
    app.tick(std::chrono::milliseconds(100), [&] {
        if (!started) {
            started = true;
            app.get_middleware<Security>().port->store(app.port());
            if (options.on_started)
                options.on_started(app.port());
        }
        if (options.lifetime_fd >= 0) {
            pollfd parent{options.lifetime_fd, POLLIN | POLLHUP, 0};
            if (poll(&parent, 1, 0) > 0 && (parent.revents & (POLLHUP | POLLERR | POLLNVAL)))
                std::raise(SIGTERM);
        }
    });
    app.bindaddr("127.0.0.1")
        .port(options.port)
        .concurrency(8)
        .websocket_max_payload(128 * 1024)
        .run();
    sessions.stop();
}
} // namespace openus
