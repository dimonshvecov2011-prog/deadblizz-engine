# Deadblizz Engine

Кроссплатформенный игровой движок на C++20. Клиент `deadblizz` использует SDL3 и Vulkan 1.3 с dynamic rendering и synchronization2; выделенный сервер `deadblizz_server` остаётся headless и использует ту же симуляцию с фиксированным шагом 60 Гц.

## Требования

- CMake 3.25 или новее и C++20-компилятор (MSVC, GCC или Clang)
- Git и [vcpkg](https://github.com/microsoft/vcpkg) в manifest mode, закреплённый на revision ниже
- Для клиента — Vulkan 1.3-capable loader/driver; валидационные слои Khronos рекомендуются для Debug
- Для компиляции GLSL — `glslc`; manifest устанавливает Windows-host tool через vcpkg `shaderc`, на Ubuntu используется системный пакет

## Получение и настройка vcpkg

Клонируйте vcpkg отдельно от репозитория и задайте переменную `VCPKG_ROOT`.

Linux (Ubuntu):

```sh
sudo apt-get update
sudo apt-get install -y build-essential autoconf autoconf-archive automake libtool pkg-config glslc \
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

На Windows установите Visual Studio 2022 с компонентом **Desktop development with C++**. Клиентская vcpkg feature устанавливает SDL3 с Vulkan, Volk, Vulkan-Headers, VMA и host-инструмент `glslc` из shaderc. На Ubuntu кроме перечисленных выше build-зависимостей требуется Vulkan 1.3 loader/driver для запуска клиента.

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

Сборка клиента компилирует `shaders/triangle.vert` и `shaders/triangle.frag` в SPIR-V через `glslc` и копирует результат в папку `shaders/` рядом с исполняемым файлом.

Чтобы настроить и собрать только headless-сервер без SDL3, Vulkan или `glslc`, отключите client feature:

```sh
cmake -S . -B build/server -DDEADBLIZZ_BUILD_CLIENT=OFF
cmake --build build/server --target deadblizz_server
```

`deadblizz_server` не создаёт окно и не линкуется с SDL3, Vulkan, platform или renderer; его можно запускать в Linux без графической сессии. Он пишет номер тика и `60 Hz` раз в секунду. Для остановки нажмите Ctrl+C.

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

Клиент использует FIFO presentation mode (vsync), логирует версию Vulkan, имя GPU, формат swapchain и FPS. В Debug validation layers включаются, если `VK_LAYER_KHRONOS_validation` доступен. Свёрнутое окно приостанавливает рендер и блокирует цикл ожиданием событий.

## Структура

```text
engine/core/          Логгер и таймер, без графических зависимостей
engine/platform/      Клиентская платформа SDL3, окно и ввод
engine/renderer/      Клиентский Vulkan context, swapchain и renderer
engine/net/           Будущий сетевой транспорт (placeholder)
engine/sim/           Общая симуляция и фиксированный тик
engine/application.*  Клиентский цикл событий, симуляции и рендера
game/client/          Приложение-клиент
game/server/          Выделенный headless-сервер
game/shared/          Общие правила и константы
assets/               Ресурсы
shaders/              GLSL-шейдеры клиентского triangle renderer
third_party/          Сторонние библиотеки (зависимости управляются vcpkg)
docs/ARCHITECTURE.md  Ограничения зависимостей и схема архитектуры
```

## Архитектурное правило

Код в `engine/core`, `engine/sim` и `game/shared` не включает заголовки SDL, Vulkan или ImGui. Сервер линкуется только с core, sim и game/shared. Подробности и направления зависимостей описаны в [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## CI и форматирование

GitHub Actions собирает client и headless server в Debug и Release на `ubuntu-latest` и `windows-latest`. Формат C++ задаётся в `.clang-format`.
