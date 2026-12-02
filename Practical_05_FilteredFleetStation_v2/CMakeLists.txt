cmake_minimum_required(VERSION 3.19)
project(Practical_05_FilteredFleetStation_v2 VERSION 2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network Charts)
qt_standard_project_setup()

# ---------- Основное приложение НСУ ----------
qt_add_executable(Practical_05_FilteredFleetStation WIN32 MACOSX_BUNDLE
    main.cpp
    mainwindow.h mainwindow.cpp mainwindow.ui
    mavlinkmanager.h mavlinkmanager.cpp
    mavlinkmessageparser.h mavlinkmessageparser.cpp
    telemetrymodel.h telemetrymodel.cpp
    uavsimulator.h uavsimulator.cpp
    altitudefilter.h altitudefilter.cpp
    complementaryfilter.h complementaryfilter.cpp
    kalmanfilter1d.h kalmanfilter1d.cpp
    fleetregistry.h fleetregistry.cpp
    telemetryhub.h telemetryhub.cpp
    flightlogger.h flightlogger.cpp
    mapprovider.h osmtileprovider.cpp
    mapscene.h mapscene.cpp
)
target_link_libraries(Practical_05_FilteredFleetStation PRIVATE
    Qt6::Core Qt6::Widgets Qt6::Network Qt6::Charts)

# ---------- Отдельный консольный эмулятор БПЛА (несколько экземпляров) ----------
qt_add_executable(uav_emulator
    tools/uav_emulator_main.cpp
    uavsimulator.h uavsimulator.cpp
    mavlinkmessageparser.h mavlinkmessageparser.cpp
)
target_link_libraries(uav_emulator PRIVATE Qt6::Core Qt6::Network)

# ---------- Внешний подписчик: проверка публикации (UDP, топики uav/<sysid>/telemetry) ----------
qt_add_executable(telemetry_subscriber
    tools/telemetry_subscriber_main.cpp
)
target_link_libraries(telemetry_subscriber PRIVATE Qt6::Core Qt6::Network)
