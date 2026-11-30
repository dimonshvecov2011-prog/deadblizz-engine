# Deadblizz Engine

Кроссплатформенный игровой движок на C++20. Клиент `deadblizz` использует SDL3 и Vulkan 1.3 с dynamic rendering и synchronization2: загружает glTF-сцену, текстуры, Lambert-освещение и directional PCF-тени. Общая headless ECS-симуляция EnTT на фиксированном тике 60 Гц использует Jolt Physics и управляемого персонажа `CharacterVirtual`; клиент интерполирует `PreviousTransform`/`Transform`, а выделенный сервер выполняет ту же физику и запускает scripted bot.

## Требования

- CMake 3.25 или новее и C++20-компилятор (MSVC, GCC или Clang)
- Git и [vcpkg](https://github.com/microsoft/vcpkg) в manifest mode на закреплённой ниже ревизии
- Для клиента — Vulkan 1.3-capable loader/driver; для Debug рекомендуется Khronos validation layers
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

На Windows установите Visual Studio 2022 с компонентом **Desktop development with C++**. Базовая vcpkg-зависимость `joltphysics` собирается локальным overlay-портом Jolt 5.7.0 с включённым `CROSS_PLATFORM_DETERMINISTIC=ON`. Vcpkg feature `assets` устанавливает fastgltf и stb_image для CPU-only загрузчика. Feature `client` добавляет SDL3 с поддержкой Vulkan, X11 и Wayland на Linux, Volk, Vulkan-Headers, VMA, Dear ImGui с SDL3/Vulkan bindings и host-инструмент `glslc` из shaderc. На Ubuntu для запуска клиента также требуется Vulkan 1.3 loader/driver.

## Сборка

Из корня репозитория выберите Debug или Release:

```sh
cmake --preset debug
cmake --build --preset debug
ctest --test-dir build/debug --output-on-failure
```

```sh
cmake --preset release
cmake --build --preset release
ctest --test-dir build/release --output-on-failure
```

Пресеты выбирают overlay-порты из `cmake/vcpkg-overlays`: порт Jolt включает кроссплатформенный детерминированный режим, а ImGui собирается с Volk для совместимости Vulkan dispatch. Jolt работает синхронно в фиксированном simulation tick через single-thread job system; дополнительный физический поток по умолчанию не создаётся.

Сборка клиента компилирует `shaders/scene.vert`, `shaders/scene.frag` и shadow shaders в SPIR-V через `glslc`; шейдеры и `assets/` копируются рядом с исполняемым файлом. Пути ресурсов разрешаются от каталога executable, поэтому запуск не зависит от текущей рабочей директории.

Чтобы настроить и собрать только headless-сервер и тесты без SDL3, Vulkan, ImGui, renderer и `glslc`, отключите client feature:

```sh
cmake -S . -B build/server -DDEADBLIZZ_BUILD_CLIENT=OFF \
  -DVCPKG_OVERLAY_PORTS=cmake/vcpkg-overlays
cmake --build build/server --target deadblizz_server deadblizz_sim_tests --parallel
ctest --test-dir build/server --output-on-failure
```

`deadblizz_server` не создаёт окно и не линкуется с SDL3, Vulkan, ImGui, platform или renderer; его можно запускать без графической сессии. Он подаёт детерминированные скриптовые команды управляемому персонажу и раз в секунду пишет в лог тик и координаты игрока. Для остановки нажмите Ctrl+C.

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

Клиент использует FIFO presentation mode (vsync) и логирует версию Vulkan, имя GPU, формат swapchain и FPS. В Debug validation layers включаются, если `VK_LAYER_KHRONOS_validation` доступен. Чтобы включить synchronization validation, задайте `VK_LAYER_VALIDATE_SYNC=1` перед запуском клиента. Свёрнутое окно приостанавливает рендер и ожидает события. Управление: **W/A/S/D** перемещают персонажа по плоскости земли, курсор задаёт направление прицела через пересечение луча камеры с землёй, **Space** выполняет прыжок, **колесо мыши** масштабирует следующую за игроком камеру, сохраняя верхний угол. WASD больше не перемещает камеру. В ImGui отображаются FPS, время кадра, GPU, настройки камеры и направленного света, shadow bias/normal offset, искусственный FPS-лимит и активные чанки.

## Физика, ввод и детерминизм

Симуляция получает только общий `InputCommand`: номер тика, world-space `move_x`/`move_z`, `aim_yaw` и битовые кнопки. SDL-ввод преобразуется в команду на каждом фиксированном тике; симуляция не зависит от SDL. `Collider`, `StaticBody` и `PlayerControlled` объявлены в `game/shared`; Jolt создает статические тела земли/ящиков и управляет капсулой игрока через `CharacterVirtual`. Размеры капсулы, скорость, ускорение и гравитация задаются общими игровыми константами. При выгрузке чанка его ECS-коллайдеры удаляются, затем `PhysicsWorld` удаляет соответствующие Jolt-тела.

Порт Jolt собран с `JPH_CROSS_PLATFORM_DETERMINISTIC`. Этот режим повышает повторяемость при одинаковом порядке вызовов, но не является обещанием bit-identical симуляции между любыми CPU, компиляторами и платформами: например, результаты некоторых broadphase-запросов могут различаться. CTest сравнивает hash одинакового потока команд в двух последовательных запусках в одном процессе.

## Тестовая сцена и лицензии

`assets/m3_test_scene.gltf` содержит процедурные mesh-прототипы: текстурированную плоскость земли, ящик и синюю капсулу игрока (mesh ID 2). Симуляция создаёт несколько ECS-ящиков и коллайдеров земли в активных чанках. Геометрия, PNG-текстуры и генератор созданы для проекта; файлы выпущены под CC0-1.0. Источник и лицензия каждого ассета перечислены в [`assets/LICENSES.md`](assets/LICENSES.md). Сцену можно воспроизвести скриптом `python3 assets/generate_m3_test_scene.py` (Python standard library).

Загрузчик glTF поддерживает статические glTF 2.0 сцены с треугольными примитивами, позициями, нормалями (или их вычислением), `TEXCOORD_0`, base-color factor и base-color текстурами. Skinning, morph targets/weights, animation, texture-coordinate set отличного от `TEXCOORD_0` и `KHR_texture_transform` пока не поддерживаются и явно приводят к ошибке загрузки.

## Структура

```text
engine/core/          Логгер и таймер, без графических зависимостей
engine/platform/      Клиентская платформа SDL3, окно и ввод
engine/assets/        CPU-only glTF 2.0 loader и структуры mesh/image/material
engine/renderer/      Vulkan context, SceneRenderer, ImGuiLayer и графические ресурсы
engine/net/           Будущий сетевой транспорт (placeholder)
engine/sim/           Общая EnTT ECS-симуляция, Jolt Physics, ввод-команды и чанки
game/client/          Приложение-клиент и glTF-backed тестовый IChunkLoader
game/server/          Выделенный headless-сервер с scripted bot
game/shared/         Общие ECS-компоненты, InputCommand, правила и физические константы
assets/               Процедурная glTF-сцена и текстуры
shaders/              GLSL-шейдеры scene и shadow renderer
docs/ARCHITECTURE.md  Ограничения зависимостей и схема архитектуры
```

`Simulation::tick(InputCommand)` выполняет фиксированный шаг физики и синхронизирует персонажа в ECS; renderer получает интерполированные `PreviousTransform`/`Transform` через alpha и не изменяет симуляцию. `ChunkManager` использует квадратные чанки 64 м, объединяет interest positions, сортирует load/unload списки и применяет hysteresis. Сервер и клиент используют одну физику; графические зависимости остаются только в клиенте. Направленные тени используют карту `D32_SFLOAT` 2048×2048 с ортографическим обрамлением видимой области камеры и PCF.

## Архитектурное правило

Код в `engine/core`, `engine/sim` и `game/shared` не включает заголовки SDL, Vulkan или ImGui. `engine/assets` не зависит от SDL/Vulkan/ImGui и загружает glTF/изображения в CPU-структуры; GPU-загрузка выполняется клиентским renderer. Сервер линкуется только с core, sim и game/shared. Подробности и направления зависимостей описаны в [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## CI и форматирование

GitHub Actions собирает клиент в Debug и Release на `ubuntu-latest` и `windows-latest`, запускает CTest, а также отдельно собирает headless-сервер и тесты без графических зависимостей. Тесты включают replay/hash команд, столкновение игрока с ящиком, удаление коллайдеров при выгрузке чанка, интерполяцию и hysteresis. Формат C++ задаётся в `.clang-format`.
