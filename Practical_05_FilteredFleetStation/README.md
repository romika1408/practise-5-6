# Practical_05_FilteredFleetStation

Практическое занятие №5 — фильтрация телеметрии и интеграция НСУ
(Qt 6.12, MinGW 64-bit, CMake, Qt Widgets + Qt Charts + Qt Network).

## Как открыть и запустить

1. Qt Creator → **File → Open File or Project…** → `CMakeLists.txt`.
2. Выбрать набор (kit) **Desktop Qt 6.12.0 MinGW 64-bit** → **Configure Project**.
3. Сборка: **Ctrl+B**. В селекторе запуска (над кнопкой ▶) три цели:
   * `Practical_05_FilteredFleetStation` — НСУ (GUI);
   * `uav_emulator` — консольный эмулятор БПЛА (аргументы: `--sysid 2 --loss 3`);
   * `telemetry_subscriber` — внешний подписчик публикации (`--port 14560 --topic uav/#`).
4. Форма окна `mainwindow.ui` открывается двойным щелчком в Qt Creator (режим **Design**).
   `QChartView` на форме — это `QGraphicsView`, «продвинутый» (Promote to…) до `QChartView`.

Эмуляторы можно запускать прямо из окна НСУ (группа «Парк БПЛА»: sysid → «Запустить»)
или отдельными процессами `uav_emulator --sysid N`. У каждого эмулятора свой порт-отправитель.

## Архитектура (цепочка сигналов)

```
UDP :14550 → MavlinkManager (MavlinkMessageParser)            — сетевой слой, о фильтрах не знает
   telemetryReceived(sysid, lat, lon, alt, trueAlt)
        → TelemetryModel (AltitudeFilter, KalmanFilter1D,      — звено фильтрации
                          ComplementaryFilter, СКО, режимы)
   telemetryFiltered(sysid, lat, lon, alt)
        → FleetRegistry (sysid, тайм-аут 3 с, счётчики seq, треки)
   vehicleUpdated ─┬→ TelemetryHub::publish → broadcast → UdpTelemetryPublisher (uav/<sysid>/telemetry)
                   ├→ FlightLogger::onTelemetry (сводка не чаще 1 раза в минуту)
                   └→ MainWindow (таблица, карта)
   vehicleLost    ─┬→ FlightLogger (critical) ─→ панель журнала / CSV
                   └→ MainWindow (Offline, серый маркер)
MapProvider (абстрактный) ← NetworkTileProvider (OSM + кэш) / OfflineTileProvider
```

Выполненные варианты: задание 1 — варианты 1, 2, 3; задание 2 — варианты 1, 2 (и треки
из реестра); задание 3 — вариант 1 (учебный UDP вместо MQTT: модуля Qt MQTT в установке нет)
и вариант 3; задание 4 — варианты 1, 2, 3.

Эмулятор: высота = истина + шум ±1 м (истинная высота передаётся в поле `relative_alt`
пакета GLOBAL_POSITION_INT); крен — ATTITUDE: `rollspeed` = гироскоп с дрейфом
(+0.001 °/с за тик), `roll` = «акселерометр» с шумом ±3°.

## Таблица для отчёта

Значения СКО видны в метках под графиком (скользящее окно 10 с, кнопка «Сбросить СКО»).
Пример измерений при шуме ±1 м, α = 0.2, Q = 0.02, R = 0.33:

| Фильтр                  | СКО, м       |
|-------------------------|--------------|
| Без фильтра (сырые)     | ≈ 0.58–0.59  |
| Экспоненциальный α=0.2  | ≈ 0.34–0.44  |
| Калман (Q=0.02, R=0.33) | ≈ 0.27–0.29  |

Вариант 1 (α оператором): изменить α спинбоксом (0.05 … 1.0) и записать СКО и
визуальное запаздывание для 2–3 значений (например 0.05 / 0.2 / 0.95).
