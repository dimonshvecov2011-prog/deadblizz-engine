# Deadblizz Engine

Кроссплатформенный скелет 3D-игрового движка на C++20. Сборка создаёт клиент `deadblizz`, статические библиотеки `deadblizz_engine`, `deadblizz_sim`, `deadblizz_core` и графически независимый консольный сервер `deadblizz_server`. Клиент и сервер используют одну симуляцию с фиксированным шагом 60 Гц.

## Требования

- CMake 3.25 или новее
- C++20-компилятор (MSVC, GCC или Clang)
- Git
- [vcpkg](https://github.com/microsoft/vcpkg) в manifest mode — SDL3 и spdlog устанавливаются автоматически.

## Получение и настройка vcpkg

Клонируйте vcpkg отдельно от репозитория и задайте переменную `VCPKG_ROOT`.

Linux (Ubuntu):

```sh
sudo apt-get update
sudo apt-get install -y build-essential autoconf autoconf-archive automake libtool pkg-config \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev \
  libxss-dev libxtst-dev libxkbcommon-dev
git clone https://github.com/microsoft/vcpkg.git "$HOME/vcpkg"
git -C "$HOME/vcpkg" checkout --detach ba33ef1a2fb3c6519e819cd767bb8fd1677f1323
"$HOME/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
export VCPKG_ROOT="$HOME/vcpkg"
```

Windows PowerShell:

```powershell
git clone https://github.com/microsoft/vcpkg.git "$env:USERPROFILE\vcpkg"
git -C "$env:USERPROFILE\vcpkg" checkout --detach ba33ef1a2fb3c6519e819cd767bb8fd1677f1323
& "$env:USERPROFILE\vcpkg\bootstrap-vcpkg.bat" -disableMetrics
$env:VCPKG_ROOT = "$env:USERPROFILE\vcpkg"
```

На Windows установите Visual Studio 2022 с компонентом **Desktop development with C++**. На Ubuntu требуются CMake и перечисленные выше build-зависимости.

## Сборка

Из корня репозитория выберите Debug или Release:

```sh
cmake --preset debug
cmake --build --preset debug
```

```sh
cmake --preset release
cmake --build --preset release
```

Сборка создаёт оба приложения. Для сборки только выделенного сервера можно запросить конкретный target:

```sh
cmake --build --preset debug --target deadblizz_server
```

`deadblizz_server` не создаёт окно и не линкуется с SDL3, platform или renderer; его можно запускать в Linux без графической сессии. Он пишет номер тика и `60 Hz` раз в секунду. Для остановки нажмите Ctrl+C.

Linux:

```sh
./build/debug/deadblizz          # клиент, окно 1280×720; закрытие — крестик или Esc
./build/debug/deadblizz_server   # headless-сервер
```

Windows (генератор Visual Studio):

```powershell
.\build\debug\Debug\deadblizz.exe
.\build\debug\Debug\deadblizz_server.exe
```

Клиент логирует FPS раз в секунду. Сервер обрабатывает SIGINT/SIGTERM и сообщает количество тиков при завершении.

## Структура

```text
engine/core/          Логгер и таймер, без графических зависимостей
engine/platform/      Клиентская платформа SDL3 и ввод
engine/renderer/      Клиентский рендерер (пока placeholder)
engine/net/           Будущий сетевой транспорт (placeholder)
engine/sim/           Общая симуляция и фиксированный тик
engine/application.*  Клиентский цикл событий, симуляции и рендера
game/client/          Приложение-клиент
game/server/          Выделенный сервер
game/shared/          Общие правила и константы
assets/               Ресурсы
shaders/              Шейдеры
third_party/          Сторонние библиотеки (зависимости управляются vcpkg)
docs/ARCHITECTURE.md  Ограничения зависимостей и схема архитектуры
```

## Архитектурное правило

Код в `engine/core`, `engine/sim` и `game/shared` не включает заголовки SDL, Vulkan или ImGui. Подробности и направления зависимостей описаны в [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## CI и форматирование

GitHub Actions собирает оба приложения в Debug и Release на `ubuntu-latest` и `windows-latest`. Формат C++ задаётся в `.clang-format`.
