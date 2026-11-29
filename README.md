# Deadblizz Engine

Минимальный кроссплатформенный скелет движка на C++20: статическая библиотека `deadblizz_engine` и приложение `deadblizz`. На этапе M0–M1 окно SDL3 обрабатывает события, приложение поддерживает клавиатуру и мышь, а главный цикл выполняет `events → update → render`.

## Требования

- CMake 3.25 или новее
- C++20-компилятор (MSVC, GCC или Clang)
- Git
- [vcpkg](https://github.com/microsoft/vcpkg) в manifest mode — зависимости SDL3 и spdlog устанавливаются автоматически при конфигурации.

## Получение и настройка vcpkg

Клонируйте vcpkg отдельно от репозитория и задайте переменную `VCPKG_ROOT`.

Linux (Ubuntu):

```sh
sudo apt-get update
sudo apt-get install -y build-essential autoconf autoconf-archive automake libtool pkg-config
git clone https://github.com/microsoft/vcpkg.git "$HOME/vcpkg"
"$HOME/vcpkg/bootstrap-vcpkg.sh" -disableMetrics
export VCPKG_ROOT="$HOME/vcpkg"
```

Windows PowerShell:

```powershell
git clone https://github.com/microsoft/vcpkg.git "$env:USERPROFILE\vcpkg"
& "$env:USERPROFILE\vcpkg\bootstrap-vcpkg.bat" -disableMetrics
$env:VCPKG_ROOT = "$env:USERPROFILE\vcpkg"
```

Убедитесь, что установлен компилятор C++: на Windows — Visual Studio 2022 с компонентом **Desktop development with C++**; на Ubuntu — CMake и перечисленные выше build-зависимости.

## Сборка и запуск

Откройте терминал в корне репозитория. Пресеты `debug` и `release` доступны на обеих платформах; первая конфигурация скачает и соберёт manifest-зависимости.

```sh
cmake --preset debug
cmake --build --preset debug
```

Для Release:

```sh
cmake --preset release
cmake --build --preset release
```

В Linux запустите `./build/debug/deadblizz` или `./build/release/deadblizz`. В Windows исполняемый файл находится в `build/debug/Debug/deadblizz.exe` (или `build/release/Release/deadblizz.exe` при генераторе Visual Studio); для одноконфигурационного генератора он будет непосредственно в каталоге соответствующей сборки.

Приложение открывает окно 1280×720. Закройте его крестиком или клавишей Esc. В терминал выводятся сообщения о старте и завершении, а также FPS примерно раз в секунду.

## Структура

```text
engine/core/          Логгер, ASSERT и таймер
engine/platform/      SDL3-окно, события и ввод
engine/renderer/      Будущий рендерер (пока пустой)
engine/application.*  Главный цикл приложения
game/                 Точка входа
assets/               Ресурсы игры
shaders/              Шейдеры
third_party/          Место для стороннего кода (зависимости управляются vcpkg)
docs/                 Документация
```

## CI и форматирование

GitHub Actions собирает Debug и Release на `ubuntu-latest` и `windows-latest`. Стиль кода задаётся в `.clang-format` (LLVM, 4 пробела); применить его можно командой `clang-format -i` к C++-файлам.
