cmake_minimum_required(VERSION 3.19)
project(Practical_06_SafeProtocolStation_v2 VERSION 2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Network)
qt_standard_project_setup()

# Общий код протокола MyProtocol (используют и НСУ, и эмулятор)
set(PROTOCOL_SOURCES
    protocolheader.h
    myprotocolparser.h myprotocolparser.cpp
)

# ---------- Защищённая НСУ ----------
qt_add_executable(Practical_06_SafeProtocolStation WIN32 MACOSX_BUNDLE
    main.cpp
    mainwindow.h mainwindow.cpp mainwindow.ui
    ${PROTOCOL_SOURCES}
    mavlinkmanager.h mavlinkmanager.cpp
    telemetrymodel.h telemetrymodel.cpp
    flightstatemachine.h flightstatemachine.cpp
    telemetryvalidator.h telemetryvalidator.cpp
    linkmonitor.h linkmonitor.cpp
    commandtracker.h commandtracker.cpp
    flightlogger.h flightlogger.cpp
    groundstation.h groundstation.cpp
)
target_link_libraries(Practical_06_SafeProtocolStation PRIVATE Qt6::Core Qt6::Widgets Qt6::Network)

# ---------- Эмулятор БПЛА с панелью имитации отказов ----------
qt_add_executable(uav_emulator WIN32 MACOSX_BUNDLE
    emulator/main.cpp
    emulator/emulatorwindow.h emulator/emulatorwindow.cpp emulator/emulatorwindow.ui
    uavsimulator.h uavsimulator.cpp
    ${PROTOCOL_SOURCES}
)
target_include_directories(uav_emulator PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(uav_emulator PRIVATE Qt6::Core Qt6::Widgets Qt6::Network)
