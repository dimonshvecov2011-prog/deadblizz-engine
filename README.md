# Deadblizz Engine

Кроссплатформенный игровой движок на C++20. Клиент `deadblizz` использует SDL3 и Vulkan 1.3 с dynamic rendering и synchronization2: открывает тестовую `.dbscene` в клиентском редакторе, загружает glTF-меши/текстуры по требованию и отображает Lambert-освещение с directional PCF-тенями. Общая headless ECS-симуляция EnTT на фиксированном тике 60 Гц использует Jolt Physics и управляемого персонажа `CharacterVirtual`; Edit-пауза отделена от Play, а выделенный сервер загружает тот же формат сцены без графических зависимостей.

## Требования

- CMake 3.25 или новее и C++20-компилятор (MSVC, GCC или Clang)
- Git и [vcpkg](https://github.com/microsoft/vcpkg) в manifest mode на закреплённой ниже ревизии
- Для клиента — Vulkan 1.3-capable loader/driver; для Debug рекомендуется Khronos validation layers
- Клиентский редактор использует Dear ImGui и ImGuizmo; эти зависимости входят только в feature `client`
- Для компиляции GLSL — `glslc`; manifest устанавливает Windows-host tool через vcpkg `shaderc`, на Ubuntu используется системный пакет

## Сколько места нужно

Ориентир по уже собранным Linux-каталогам в текущем рабочем окружении: около **0,69 ГБ** занимает `vcpkg_installed` на один пресет/triplet, полный `build/debug` — около **1,4 ГБ**, `build/release` — около **0,75 ГБ**. Это измерения Linux; Windows/MSVC использует отдельный triplet, а Debug `.obj`/PDB могут заметно увеличить объём. Для первого полного набора Windows Debug и Release разумно иметь **не менее 6–10 ГБ свободного места** под сборочные деревья, пакеты и временные загрузки; реальный размер зависит от кэша и окружения.

Освободить временные данные vcpkg и сборки можно после остановки всех сборочных процессов.

Linux:

```sh
rm -rf "$VCPKG_ROOT/buildtrees" "$VCPKG_ROOT/downloads" build
```

Windows PowerShell:

```powershell
Remove-Item -Recurse -Force "$env:VCPKG_ROOT\buildtrees", "$env:VCPKG_ROOT\downloads", .\build -ErrorAction SilentlyContinue
```

Удаление `build/` также удаляет установленный для этих конфигураций `vcpkg_installed`; следующая сборка скачает/соберёт зависимости заново.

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

Для экономии места используйте lite-пресеты. Они отключают тесты (включая Catch2 и `net_bot`) и собирают только `deadblizz` и `deadblizz_server`:

```sh
cmake --preset debug-lite
cmake --build --preset debug-lite --parallel
cmake --preset release-lite
cmake --build --preset release-lite --parallel
```

Чтобы убедиться, что запущен свежий клиент и узнать встроенный Git revision, выполните `deadblizz --help` (в Windows — `deadblizz.exe --help`). Версия вида `0.6.2+<hash>` также печатается первой строкой лога клиента и сервера.

Пресеты выбирают overlay-порты из `cmake/vcpkg-overlays`: порт Jolt включает кроссплатформенный детерминированный режим, а ImGui собирается с Volk для совместимости Vulkan dispatch. Jolt работает синхронно в фиксированном simulation tick через single-thread job system; дополнительный физический поток по умолчанию не создаётся.

Сборка клиента компилирует `shaders/scene.vert`, `shaders/scene.frag` и shadow shaders в SPIR-V через `glslc`; шейдеры и `assets/` копируются рядом с исполняемым файлом. Пути ресурсов разрешаются от каталога executable, поэтому запуск не зависит от текущей рабочей директории.

Чтобы настроить и собрать только headless-сервер и тесты без SDL3, Vulkan, ImGui, renderer и `glslc`, отключите client feature:

```sh
cmake -S . -B build/server -DDEADBLIZZ_BUILD_CLIENT=OFF \
  -DVCPKG_OVERLAY_PORTS=cmake/vcpkg-overlays
cmake --build build/server --target deadblizz_server deadblizz_sim_tests deadblizz_scene_tests --parallel
ctest --test-dir build/server --output-on-failure
```

`deadblizz_server` не создаёт окно и не линкуется с SDL3, Vulkan, ImGui, platform, renderer или editor; его можно запускать без графической сессии. Он подаёт детерминированные скриптовые команды управляемому персонажу и раз в секунду пишет в лог тик и координаты игрока. Параметр `--scene <путь>` загружает тот же `.dbscene`, что использует клиент; `--validate-only` загружает сцену и завершает проверку, не запуская серверный цикл. Для остановки обычного сервера нажмите Ctrl+C.

Linux:

```sh
./build/debug/deadblizz          # клиент, окно 1280×720
./build/debug/deadblizz_server   # headless-сервер со scripted bot
./build/debug/deadblizz_server --scene assets/scenes/test.dbscene --validate-only
```

Для сетевой игры запустите авторитетный сервер и два клиента в отдельных терминалах. После рукопожатия сервер передаёт клиенту проверенное описание `.dbscene`; glTF-ассеты, на которые ссылается сцена, должны быть установлены у клиента:

```sh
./build/debug/deadblizz_server --scene assets/scenes/test.dbscene --port 7777 --max-players 16
./build/debug/deadblizz --connect 127.0.0.1:7777 --name Alice
./build/debug/deadblizz --connect 127.0.0.1:7777 --name Bob
```

Для тестирования сетевых условий клиент принимает `--sim-latency-ms <n>` и
`--sim-loss-percent <0..100>`, например `--connect 127.0.0.1:7777 --name Alice
--sim-latency-ms 100 --sim-loss-percent 5`. Схема сообщений, prediction/reconciliation,
interest management и ограничения описаны в [`docs/NETWORK.md`](docs/NETWORK.md).

Windows (генератор Visual Studio):

```powershell
.\build\debug\Debug\deadblizz.exe
.\build\debug\Debug\deadblizz_server.exe
.\build\debug\Debug\deadblizz_server.exe --scene assets\scenes\test.dbscene --validate-only
```

Клиент по умолчанию использует FIFO presentation mode (vsync); выберите `--present-mode fifo|mailbox|immediate`, чтобы запросить другой режим. Недоступный режим автоматически переходит на FIFO с предупреждением. В Debug validation layers включаются, если `VK_LAYER_KHRONOS_validation` доступен; `--no-validation` отключает их, а `VK_LAYER_VALIDATE_SYNC=1` запрашивает synchronization validation у слоя. `--unfocused-fps <n>` (по умолчанию 30; `0` отключает self-cap) ограничивает частоту рендера при потере фокуса/occlusion; фиксированная симуляция и polling сети продолжаются в главном цикле, а при пропущенном рендере используется ожидание SDL до 2 мс. Клиент ограничивает догоняние пятью тиками за кадр и сбрасывает накопленный backlog. ImGui и лог показывают frame/update, Vulkan CPU stages, network poll/prediction/reconcile, polls/s и dropped ticks. Для двух клиентов используйте `tools/perf_two_clients.sh` или `tools/perf_two_clients.ps1`; в Windows можно запустить `tools\perf_two_clients.cmd` (не требует менять ExecutionPolicy), например `tools\perf_two_clients.cmd -BuildDir build\debug-lite`. Скрипт сам найдёт исполняемые файлы, остановит сервер после закрытия обоих окон и покажет последние строки `Performance FPS`; логи появятся в `perf-logs/`. Подробности и известные ограничения описаны в [`docs/PERFORMANCE.md`](docs/PERFORMANCE.md). В **Edit** симуляция остановлена: **RMB + W/A/S/D** управляют свободной камерой, колесо меняет скорость камеры; клавиши **W/E/R** переключают translate/rotate/scale gizmo. **Play** запускает физическую симуляцию с персонажем, **Stop** восстанавливает снимок Edit-сцены; изменения Play не сохраняются. Меню поддерживает New/Open/Save/Save As/Undo/Redo.

## Физика, ввод и детерминизм

Симуляция получает только общий `InputCommand`: номер тика, world-space `move_x`/`move_z`, `aim_yaw` и битовые кнопки. SDL-ввод преобразуется в команду на каждом фиксированном тике; симуляция не зависит от SDL. `Collider`, `StaticBody` и `PlayerControlled` объявлены в `game/shared`; Jolt создает статические тела земли/ящиков и управляет капсулой игрока через `CharacterVirtual`. Размеры капсулы, скорость, ускорение и гравитация задаются общими игровыми константами. При выгрузке чанка его ECS-коллайдеры удаляются, затем `PhysicsWorld` удаляет соответствующие Jolt-тела.

Порт Jolt собран с `JPH_CROSS_PLATFORM_DETERMINISTIC`. Этот режим повышает повторяемость при одинаковом порядке вызовов, но не является обещанием bit-identical симуляции между любыми CPU, компиляторами и платформами: например, результаты некоторых broadphase-запросов могут различаться. CTest сравнивает hash одинакового потока команд в двух последовательных запусках в одном процессе.

## Тестовая сцена и лицензии

`assets/scenes/test.dbscene` — версионированная JSON-сцена с семью сущностями, стабильными `uint64` ID, землёй и ящиками с Jolt-коллайдерами, игроком и направленным светом. `MeshRef` ссылается на CPU/GPU glTF-ассет по относительному пути `m3_test_scene.gltf`; реестр `engine/assets` сканирует `assets/`, загружает сцены по требованию и кэширует их. Сам `assets/m3_test_scene.gltf` содержит процедурные mesh-прототипы: текстурированную плоскость земли, ящик и синюю капсулу игрока. Геометрия, PNG-текстуры и генератор созданы для проекта; файлы выпущены под CC0-1.0. Источник и лицензия каждого ассета перечислены в [`assets/LICENSES.md`](assets/LICENSES.md). Сцену glTF можно воспроизвести скриптом `python3 assets/generate_m3_test_scene.py` (Python standard library).

Загрузчик glTF поддерживает статические glTF 2.0 сцены с треугольными примитивами, позициями, нормалями (или их вычислением), `TEXCOORD_0`, base-color factor и base-color текстурами. Skinning, morph targets/weights, animation, texture-coordinate set отличного от `TEXCOORD_0` и `KHR_texture_transform` пока не поддерживаются и явно приводят к ошибке загрузки.

## Структура

```text
engine/core/          Логгер и таймер, без графических зависимостей
engine/platform/      Клиентская SDL3-платформа, окно и ввод (отдельный target)
engine/assets/        CPU-only glTF 2.0 loader, реестр и mesh bounds
engine/renderer/      Vulkan context, SceneRenderer, ImGuiLayer и графические ресурсы
engine/editor/        Клиентский редактор сцен, gizmo, picking и история изменений
engine/net/           ITransport, ENet и симуляторы транспортных условий
engine/sim/           Общая EnTT ECS-симуляция, Jolt Physics, ввод-команды и чанки
game/client/          Точка входа клиента
game/server/          Выделенный headless-сервер с scripted bot
game/shared/         Общие ECS-компоненты, InputCommand, правила и физические константы
assets/               Процедурная glTF-сцена и текстуры
shaders/              GLSL-шейдеры scene и shadow renderer
docs/ARCHITECTURE.md  Ограничения зависимостей и схема архитектуры
```

`Simulation::tick(InputCommand)` выполняет фиксированный шаг физики и синхронизирует персонажа в ECS; renderer получает интерполированные `PreviousTransform`/`Transform` через alpha и не изменяет симуляцию. `ChunkManager` использует квадратные чанки 64 м, объединяет interest positions, сортирует load/unload списки и применяет hysteresis. Сервер и клиент используют одну физику; графические зависимости остаются только в клиенте. Направленные тени используют карту `D32_SFLOAT` 2048×2048 с ортографическим обрамлением видимой области камеры и PCF.

## Архитектурное правило

Код в `engine/core`, `engine/sim` и `game/shared` не включает заголовки SDL, Vulkan, ImGui или editor. `engine/assets` не зависит от SDL/Vulkan/ImGui и загружает glTF/изображения в CPU-структуры; GPU-загрузка выполняется клиентским renderer. `engine/editor` зависит от client renderer/platform/ImGui, но зависимости не направлены обратно: сервер линкуется только с core, sim и game/shared. Подробности и направления зависимостей описаны в [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md).

## CI и форматирование

GitHub Actions собирает клиент в Debug и Release на `ubuntu-latest` и `windows-latest`, запускает CTest, а также отдельно собирает headless-сервер, сетевые тесты и бота без графических зависимостей. CTest включает protocol/transport tests, server/client in-memory tests и 30-секундный localhost ENet smoke с двумя ботами, начинающими без локальной сцены; smoke проверяет взаимную видимость и сравнивает prediction с авторитетным snapshot. Отдельный детерминированный headless-тест проверяет схождение prediction и плавность remote movement при 100 мс задержки и 5% потерь. Формат C++ задаётся в `.clang-format`.
