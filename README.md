# Deadblizz Engine

Кроссплатформенный игровой движок на C++20. Клиент `deadblizz` использует SDL3 и Vulkan 1.3 с dynamic rendering и synchronization2: загружает glTF-сцену, текстуры, Lambert-освещение и directional PCF-тени. Игровой мир живёт в общей headless ECS-симуляции на EnTT; клиент интерполирует `PreviousTransform`/`Transform` и отображает только сущности в активных чанках. Выделенный сервер `deadblizz_server` запускает те же системы с фиксированным шагом 60 Гц.

## Требования

- CMake 3.25 или новее и C++20-компилятор (MSVC, GCC или Clang)
- Git и [vcpkg](https://github.com/microsoft/vcpkg) в manifest mode на закреплённой ниже ревизии
- Для клиента — Vulkan 1.3-capable loader/driver; валидационные слои Khronos рекомендуются для Debug
- Для компиляции GLSL — `glslc`; manifest устанавливает Windows-host tool через vcpkg `shaderc`, на Ubuntu используется системный пакет

## Получение и настройка vcpkg

Клонируйте vcpkg отдельно от репозитория и задайте переменную `VCPKG_ROOT`.

Linux (Ubuntu):

```sh
sudo apt-get update
sudo apt-get install -y build-essential autoconf autoconf-archive automake libtool pkg-config glslc bison libvulkan-dev \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxrender-dev \
  libwayland-dev libegl-dev libudev-dev libxss-dev libxtst-dev libxkbcommon-dev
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

На Windows установите Visual Studio 2022 с компонентом **Desktop development with C++**. Vcpkg feature `assets` устанавливает fastgltf и stb_image для CPU-only загрузчика. Feature `client` добавляет SDL3 с поддержкой Vulkan, X11 и Wayland на Linux, Volk, Vulkan-Headers, VMA, Dear ImGui с SDL3/Vulkan bindings и host-инструмент `glslc` из shaderc. На Ubuntu кроме перечисленных build-зависимостей требуется Vulkan 1.3 loader/driver для запуска клиента.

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

Оба пресета автоматически выбирают overlay-порт `cmake/vcpkg-overlays/imgui`: он собирает Vulkan backend Dear ImGui с Volk, как и renderer, чтобы избежать несовместимости Vulkan loader dispatch.

Сборка клиента компилирует `shaders/scene.vert`, `shaders/scene.frag` и shadow shaders в SPIR-V через `glslc`; shader files и `assets/` копируются рядом с исполняемым файлом. Пути ресурсов разрешаются от каталога executable, поэтому запуск не зависит от текущей рабочей директории.

Чтобы настроить и собрать только headless-сервер без SDL3, Vulkan, ImGui, renderer и `glslc`, отключите client feature:

```sh
cmake -S . -B build/server -DDEADBLIZZ_BUILD_CLIENT=OFF
cmake --build build/server --target deadblizz_server
```

Для headless-тестов симуляции:

```sh
cmake -S . -B build/server -DDEADBLIZZ_BUILD_CLIENT=OFF -DDEADBLIZZ_BUILD_TESTS=ON
cmake --build build/server --target deadblizz_server deadblizz_sim_tests
ctest --test-dir build/server --output-on-failure
```

`deadblizz_server` не создаёт окно и не линкуется с SDL3, Vulkan, ImGui, platform или renderer; его можно запускать без графической сессии. Он пишет номер тика, `60 Hz`, число ECS-сущностей и активных чанков раз в секунду. Для остановки нажмите Ctrl+C.

Linux:

```sh
./build/debug/deadblizz          # клиент, окно 1280×720
./build/debug/deadblizz_server   # headless-сервер
```

Windows (генератор Visual Studio):

```powershell
.\build\debug\Debug\deadblizz.exe
.\build\debug\Debug\deadblizz_server.exe
```

Клиент использует FIFO presentation mode (vsync) и логирует версию Vulkan, имя GPU, формат swapchain и FPS. В Debug validation layers включаются, если `VK_LAYER_KHRONOS_validation` доступен. Свёрнутое окно приостанавливает рендер и ожидает события. Управление камерой: **W/A/S/D** перемещают точку, на которую она смотрит, по земле; **колесо мыши** меняет высоту. В ImGui отображаются FPS, время кадра, GPU, настройки камеры и направленного света, shadow bias/normal offset, искусственный FPS-лимит и список активных чанков.

## Тестовая сцена и лицензии

`assets/m3_test_scene.gltf` — оригинальная процедурная сцена: текстурированная плоскость и несколько ящиков. Её геометрия, PNG-текстуры и генератор созданы для проекта; файлы выпущены под CC0-1.0. Источник и лицензия каждого ассета перечислены в [`assets/LICENSES.md`](assets/LICENSES.md). Сцену можно воспроизвести скриптом `python3 assets/generate_m3_test_scene.py` (Python standard library).

Загрузчик M3 поддерживает статические glTF 2.0 сцены с треугольными примитивами, позициями, нормалями (или их вычислением), `TEXCOORD_0`, base-color factor и base-color текстурой. Skinning, morph targets/weights, animation, texture-coordinate set отличного от `TEXCOORD_0` и `KHR_texture_transform` пока не поддерживаются и явно приводят к ошибке загрузки.

## Структура

```text
engine/core/          Логгер и таймер, без графических зависимостей
engine/platform/      Клиентская платформа SDL3, окно и ввод
engine/assets/        CPU-only glTF 2.0 loader и структуры mesh/image/material
engine/renderer/      Vulkan context, SceneRenderer, ImGuiLayer и графические ресурсы
engine/net/           Будущий сетевой транспорт (placeholder)
engine/sim/           Общая EnTT ECS-симуляция, интерполяция и стриминг чанков
engine/application.*  Клиентский цикл и сборка render instances из симуляции
game/client/          Приложение-клиент и glTF-backed тестовый IChunkLoader
game/server/          Выделенный headless-сервер
game/shared/          ECS-компоненты, общие правила и константы
assets/               Тестовая glTF-сцена и текстуры
shaders/              GLSL-шейдеры scene и shadow renderer
third_party/          Сторонние библиотеки (зависимости управляются vcpkg)
docs/ARCHITECTURE.md  Ограничения зависимостей и схема архитектуры
```

Компоненты `Transform`, `PreviousTransform`, `MeshRef` и `Velocity` объявлены в `game/shared`.
`Simulation::tick()` выполняет системы в фиксированном порядке; renderer получает интерполированные
трансформы через alpha, не изменяя симуляцию. `ChunkManager` использует квадратные чанки 64 м,
объединяет несколько interest positions, сортирует load/unload списки и применяет hysteresis. Его
`IChunkLoader` можно подключить как в клиенте, так и на сервере; клиентский тестовый адаптер использует
M3 glTF-сцену. Направленные тени используют одну карту `D32_SFLOAT` 2048×2048 с ортографическим
обрамлением видимой области камеры и PCF.

## Архитектурное правило

Код в `engine/core`, `engine/sim` и `game/shared` не включает заголовки SDL, Vulkan или ImGui. `engine/assets` не зависит от SDL/Vulkan/ImGui и загружает glTF/изображения в CPU-структуры; GPU-загрузка выполняется клиентским renderer. Сервер линкуется только с core, sim и game/shared. Подробности и направления зависимостей описаны в [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## CI и форматирование

GitHub Actions собирает клиент в Debug и Release на `ubuntu-latest` и `windows-latest`, запускает CTest,
а также отдельно собирает headless-сервер и тесты без графических зависимостей. Формат C++ задаётся в `.clang-format`.
