# Модуль порта на Godot (GDExtension)

## Назначение
Порт движка в Godot 4 как нативное расширение (вариант B, GDExtension): класс
`Worldforge`, отдающий в Godot meta/эпохи/угрозы (с армиями)/легенды/веры.

## Что внутри
- `gdextension/` — C++-обвязка: `worldforge_node.{h,cpp}`, `register_types.*`,
  `SConstruct` (сборка расширения).
- `worldforge/` — проект Godot: `project.godot`, `main.tscn`, `main.gd` (UI + i18n
  EN/RU), `worldforge.gdextension`, `icon.svg`, `map/` (копии карт `.world`).
- `fetch_godot_cpp.sh` — подтянуть godot-cpp нужной версии.
- `README.md` — инструкция по сборке.

## Как собрать (у пользователя)
```bash
./fetch_godot_cpp.sh 4.3
cd gdextension && scons platform=<linux|windows|macos> target=template_release
# затем открыть worldforge/ в Godot 4
```

## Статус
Необязательная полировка (хвост ТЗ). Можно добавить датированные записи мест и тот же
переключатель языка, что в HTML-вьюере.

## Зависимости
Использует исходники движка из `src/` (модули 02,03,06,07,08) и карты (модуль 01).
