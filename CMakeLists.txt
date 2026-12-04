cmake_minimum_required(VERSION 3.19)
project(reversi VERSION 1.2.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets)
# Partie ueber Bluetooth (zwei Handys): braucht das Zusatzmodul "Qt Connectivity" (Qt Bluetooth).
# Fehlt es, wird ohne Bluetooth gebaut und der Modus nicht angeboten.
find_package(Qt6 OPTIONAL_COMPONENTS Bluetooth)
find_package(Threads REQUIRED)

# Spiellogik und Engine ohne Qt (auch fuer die Tests)
set(ENGINE_SOURCES
    src/engine.cpp
    src/evaluation.cpp
    src/game.cpp
    src/patterneval.cpp
    src/openingbook.cpp
)

# Desktop (x86-64): AVX2/BMI2/POPCNT nutzen (Haswell 2013 und neuer), gemessen ~12 % schneller.
# Auf sehr alten CPUs abschalten: -DREVERSI_AVX2=OFF
option(REVERSI_AVX2 "Desktop-Build mit AVX2" ON)

set(REVERSI_X86_DESKTOP OFF)
if(NOT ANDROID AND CMAKE_SYSTEM_PROCESSOR MATCHES "AMD64|x86_64|amd64")
    set(REVERSI_X86_DESKTOP ON)
endif()
if(REVERSI_AVX2 AND REVERSI_X86_DESKTOP)
    if(MSVC)
        add_compile_options(/arch:AVX2)
    else()
        add_compile_options(-mavx2 -mbmi2 -mpopcnt)
    endif()
endif()

qt_add_executable(reversi WIN32
    src/main.cpp
    src/reversigui.cpp
    src/boardwidget.cpp
    src/messageoverlay.cpp
    src/checkboxstyle.cpp
    src/bluetoothlink.cpp
    src/bluetoothlobby.cpp
    src/matchpanel.cpp
    src/egaroucidplayer.cpp
    ${ENGINE_SOURCES}
    include/bitboard.h
    include/boardwidget.h
    include/messageoverlay.h
    include/checkboxstyle.h
    include/bluetoothlink.h
    include/bluetoothlobby.h
    include/matchpanel.h
    include/egaroucidplayer.h
    include/engine.h
    include/evaluation.h
    include/game.h
    include/reversigui.h
    include/transpositiontable.h
    include/ui_reversigui.h
    include/patterneval.h
    include/openingbook.h
)
target_include_directories(reversi PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(reversi PRIVATE Qt6::Widgets Threads::Threads)
target_compile_definitions(reversi PRIVATE APP_VERSION="${PROJECT_VERSION}")

# Gelernte Bewertung (Stufe 10): data/reversi_eval.bin wird eingebaut, falls vorhanden (so kommt sie
# auch aufs Handy). Erzeugt wird sie am Desktop per Knopf "Training starten" (Daten: Egaroucid).
# Aendert sich der Ordner data/ (neue Datei), konfiguriert CMake beim naechsten Build automatisch neu.
file(MAKE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/data)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/data)
# Fenster-Icon (alle Plattformen) und Programmsymbol der EXE (Windows)
qt_add_resources(reversi "app_icon" PREFIX "/" FILES resources/icon.png)
if(WIN32)
    target_sources(reversi PRIVATE resources/reversi.rc)
endif()

set(LEARNED_FILES "")
foreach(learned reversi_eval.bin reversi_book.bin)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/data/${learned})
        list(APPEND LEARNED_FILES data/${learned})
    endif()
endforeach()
if(LEARNED_FILES)
    qt_add_resources(reversi "learned_data" PREFIX "/" FILES ${LEARNED_FILES})
    message(STATUS "Gelernte Daten eingebaut: ${LEARNED_FILES}")
else()
    message(STATUS "Gelernte Bewertung: keine (Stufe 10 spielt wie Stufe 9, bis trainiert wurde)")
endif()

if(NOT ANDROID)
    # Training und Match gegen Egaroucid (nur Desktop): Daten, Programm und Ergebnisse liegen im Projektordner
    target_sources(reversi PRIVATE src/trainer.cpp src/trainingpanel.cpp include/trainer.h include/trainingpanel.h)
    target_compile_definitions(reversi PRIVATE REVERSI_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
endif()

if(TARGET Qt6::Bluetooth)
    target_link_libraries(reversi PRIVATE Qt6::Bluetooth)
    target_compile_definitions(reversi PRIVATE REVERSI_BLUETOOTH)
    if(ANDROID AND COMMAND qt_add_android_permission)
        # Android 12+: "Geraete in der Naehe"; Android 9-11: klassische Rechte + Standort fuer die Suche
        foreach(permission BLUETOOTH_SCAN BLUETOOTH_CONNECT BLUETOOTH_ADVERTISE)
            qt_add_android_permission(reversi NAME android.permission.${permission})
        endforeach()
        foreach(permission BLUETOOTH BLUETOOTH_ADMIN ACCESS_FINE_LOCATION)
            qt_add_android_permission(reversi NAME android.permission.${permission} ATTRIBUTES maxSdkVersion 30)
        endforeach()
    endif()
    message(STATUS "Bluetooth-Partie: an")
else()
    message(STATUS "Bluetooth-Partie: aus (Qt Bluetooth nicht gefunden - im Qt Maintenance Tool 'Qt Connectivity' installieren)")
endif()

# Android: Versionscode wird aus der Version berechnet (1.0.2 -> 10002) und steigt so automatisch.
math(EXPR ANDROID_VERSION_CODE "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
set_target_properties(reversi PROPERTIES
    QT_ANDROID_APP_NAME "Reversi"
    QT_ANDROID_PACKAGE_NAME "de.maile.reversi"
    QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
    QT_ANDROID_VERSION_CODE ${ANDROID_VERSION_CODE}
    QT_ANDROID_MIN_SDK_VERSION 28
    # Bibliotheken komprimiert in die APK packen: APK etwa halb so gross (~14 statt ~31 MB),
    # dafuer werden sie bei der Installation entpackt (etwas mehr Speicher auf dem Geraet).
    QT_ANDROID_LEGACY_PACKAGING TRUE
    # App-Icon: android/res/mipmap-* (adaptiv ab Android 8), erzeugt mit tools/make_icon.py
    QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/android
    QT_ANDROID_APP_ICON "@mipmap/ic_launcher"
)
# Das Spiel zeichnet alles selbst und laedt keine Bilder/Icons: diese Plugins nicht mitliefern.
qt_import_plugins(reversi EXCLUDE_BY_TYPE imageformats iconengines)

if(NOT ANDROID)
    # Tests (perft, Spielablauf, Endspiel exakt, Stufen) und Benchmark - im Release-Build laufen lassen.
    foreach(tool engine_test benchmark)
        add_executable(${tool} tests/${tool}.cpp ${ENGINE_SOURCES})
        target_include_directories(${tool} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/tests)
        target_link_libraries(${tool} PRIVATE Threads::Threads)
    endforeach()
    # Training ohne Oberflaeche: train_tool <Projektordner> <Ausgabe.bin> [Stellungen/Phase] [Kalibrier-Tiefe] [Threads]
    add_executable(train_tool tests/train_tool.cpp src/trainer.cpp ${ENGINE_SOURCES})
    target_include_directories(train_tool PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(train_tool PRIVATE Threads::Threads)
endif()
