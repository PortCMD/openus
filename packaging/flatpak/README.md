# Openus для Flatpak

Скрипт `scripts/build-flatpak.sh` собирает Openus внутри GNOME SDK 50, устанавливает
для текущего пользователя и создаёт файл `.flatpak`. В меню приложений появляется
Openus с иконкой из `assets/app-icon.png`. Обычная сборка и интерфейс не меняются.

## Подготовка Linux

Ubuntu / Debian:

```sh
sudo apt update
sudo apt install flatpak flatpak-builder
```

Fedora:

```sh
sudo dnf install flatpak flatpak-builder
```

Arch:

```sh
sudo pacman -S flatpak flatpak-builder
```

Сборка выполняется **на Linux**, из обычной пользовательской сессии, без `sudo`.
С macOS используйте Linux-машину или виртуальную машину. Системные пакеты
разработчика GTK, WebKitGTK, libssh2 и CMake устанавливать не нужно: инструменты
и библиотеки предоставляет SDK. При первом запуске нужен интернет и несколько
гигабайт свободного места для SDK, runtime и кэша сборки.

## Сборка и установка

Из корня проекта:

```sh
sh scripts/build-flatpak.sh
```

Скрипт добавляет пользовательский remote Flathub, если его ещё нет, загружает
необходимые SDK/runtime, собирает libssh2 и Openus, устанавливает/обновляет приложение
только для текущего пользователя. Публикация в Flathub или другой сервис не выполняется.
Повторная сборка использует кэш. Перед установкой скрипт проверяет запуск бинарника
в runtime (без SDK), создаёт пакет и переустанавливает приложение из него, сохраняя
пользовательские данные. Запуск после установки:

```sh
flatpak run --user com.openus.Openus
# Или соберите, установите и сразу откройте окно:
sh scripts/build-flatpak.sh --run
```

Также Openus можно открыть из меню приложений. После первой настройки Flatpak
может потребоваться выйти из пользовательской сессии и войти снова для обновления
путей поиска ярлыков.

Только собрать пакет, без установки:

```sh
sh scripts/build-flatpak.sh --build-only
```

Готовый пакет — `build/flatpak/x86_64/Openus-x86_64.flatpak` на Intel/AMD или
`build/flatpak/aarch64/Openus-aarch64.flatpak` на ARM64. Архитектура определяется
автоматически; это отдельные сборки, не кросс-компиляция.

Установка полученного файла на другом Linux-компьютере с Flatpak:

```sh
flatpak install --user ./Openus-x86_64.flatpak
flatpak run --user com.openus.Openus
```

Используйте файл для архитектуры получателя. `.flatpak` содержит приложение и
libssh2, но GNOME Platform при необходимости скачивается отдельно из Flathub.
Для автоматических обновлений у получателей потребуется отдельный репозиторий;
этот скрипт создаёт локальную сборку и переносимый установочный файл.

## Разрешения и данные

- Сеть — SSH/SFTP и локальный HTTP/WebSocket-бэкенд.
- Wayland, резервный X11 и GPU — окно WebView.
- Secret Service (`org.freedesktop.secrets`) — пароли и приватные ключи.
- Домашний каталог — перетаскивание локальных файлов в SFTP. Выбор файлов и
  сохранение через диалоги используют `GtkFileChooserNative` с поддержкой порталов.

Нужны работающий пользовательский Secret Service (например, GNOME Keyring) и
xdg-desktop-portal с подходящим backend для окружения рабочего стола. Например,
в GNOME это xdg-desktop-portal-gnome, в KDE — xdg-desktop-portal-kde; для других
окружений может подойти xdg-desktop-portal-gtk. Обычно они уже установлены.

База профилей находится в
`~/.var/app/com.openus.Openus/data/openus/openus.sqlite3`. Секреты остаются в
системной связке ключей. Это отдельное пространство данных относительно обычной
Linux-сборки; существующие профили и секреты автоматически не переносятся.
Пересборка и обновление Flatpak не удаляют данные.

Удаление приложения с сохранением данных:

```sh
flatpak uninstall --user com.openus.Openus
```

## Устройство сборки

`com.openus.Openus.json` закрепляет runtime и версии исходников Crow, Asio,
nlohmann/json, webview и libssh2 с SHA-256. Загрузка выполняется flatpak-builder;
сетевой доступ во время компиляции не нужен. Исходники проекта перечислены явно:
локальные `.deps`, `.openus`, `.git`, `build`, базы и тестовые SSH-ключи в пакет
не копируются. Лицензии зависимостей включены в `share/licenses`.

При необходимости обновить GNOME runtime меняйте одновременно `runtime-version`
в манифесте и указание версии в документации. Проверьте наличие `gtk+-3.0`,
`webkit2gtk-4.1`, `sqlite3` и `libsecret-1` в SDK. Для проверки на Linux:

```sh
flatpak run --command=pkg-config org.gnome.Sdk//50 \
  --modversion gtk+-3.0 webkit2gtk-4.1 sqlite3 libsecret-1
```

Документация: [сборка Flatpak](https://docs.flatpak.org/en/latest/first-build.html),
[порталы GTK](https://docs.flatpak.org/en/latest/portals.html),
[состав GNOME SDK 50](https://raw.githubusercontent.com/GNOME/gnome-build-meta/gnome-50/elements/sdk-platform.bst).
