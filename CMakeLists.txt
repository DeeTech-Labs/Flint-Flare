cmake_minimum_required(VERSION 3.21)
set(FLINT_PLATFORM_DIR "${CMAKE_CURRENT_LIST_DIR}/platform" CACHE PATH "IgniteSDK checkout (defaults to the pinned submodule)")
if(NOT EXISTS "${FLINT_PLATFORM_DIR}/include/flint/contracts.h")
    message(FATAL_ERROR "Initialize IgniteSDK: git submodule update --init --recursive")
endif()
file(READ "${FLINT_PLATFORM_DIR}/include/flint/contracts.h" FLINT_PLATFORM_CONTRACTS)
if(NOT FLINT_PLATFORM_CONTRACTS MATCHES "ContractRevision[ \t]*=[ \t]*0x20261115[ \t]*;")
    message(FATAL_ERROR "Flare requires IgniteSDK ContractRevision 0x20261115. Initialize the checked-in platform submodule, or configure FLINT_PLATFORM_DIR to a compatible checkout. Existing sibling SDK overrides must be updated explicitly.")
endif()
if(NOT FLINT_PLATFORM_CONTRACTS MATCHES "DeviceProfile[ \t]*=[ \t]*\"flint_spark\"[ \t]*;")
    message(FATAL_ERROR "Flare requires the flint_spark SDK device profile. Update the platform submodule or your FLINT_PLATFORM_DIR checkout.")
endif()
project(FlintFlare VERSION 0.4.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Qt6 6.5 REQUIRED COMPONENTS Quick QuickControls2 SerialPort Bluetooth Widgets ShaderTools)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Qt6 6.5 REQUIRED COMPONENTS DBus)
endif()
qt_standard_project_setup(REQUIRES 6.5)
include(CTest)
set(FLINT_PLATFORM_TESTS ${BUILD_TESTING} CACHE BOOL "Portable runtime tests" FORCE)
add_subdirectory("${FLINT_PLATFORM_DIR}" platform)
# Consume the SDK's build-local outputs, never source-tree package snapshots.
get_directory_property(FLINT_FACTORY_DIR DIRECTORY "${FLINT_PLATFORM_DIR}" DEFINITION FLINT_FACTORY_DIR)
get_directory_property(FLINT_EXAMPLES_DIR DIRECTORY "${FLINT_PLATFORM_DIR}" DEFINITION FLINT_EXAMPLES_DIR)
set(FLINT_BLE_SOURCES
    src/device/BleTransport.cpp src/device/BleTransport.h
    src/device/BluezDiscoverySession.cpp src/device/BluezDiscoverySession.h
    src/device/BluezPairingAgent.cpp src/device/BluezPairingAgent.h
    src/device/BluezGattSession.cpp src/device/BluezGattSession.h
)
# The SDK provides the host clock selection shared with its desktop scenario runner.
set_property(SOURCE src/platform_app/PlatformClient.cpp APPEND PROPERTY
    INCLUDE_DIRECTORIES "${FLINT_PLATFORM_DIR}/tools")
set(STUDIO_SOURCES src/platform_app/Studio.cpp src/platform_app/Studio.h
    src/platform_app/StudioCanvas.cpp src/platform_app/StudioCanvas.h)
set(FLINT_APP_SOURCES
    src/platform_app/DeviceDiagnostics.cpp src/platform_app/DeviceDiagnostics.h
    src/platform_app/WatchTimeZone.cpp src/platform_app/WatchTimeZone.h
    src/platform_app/BackgroundServices.cpp src/platform_app/BackgroundServices.h
    src/platform_app/Sensors.cpp src/platform_app/Sensors.h
    src/platform_app/PlatformClient.cpp src/platform_app/PlatformClient.h
    src/platform_app/IgniteHub.cpp src/platform_app/IgniteHub.h
    src/platform_app/Preview.cpp src/platform_app/Preview.h
    src/platform_app/CompanionService.cpp src/platform_app/CompanionService.h
    ${STUDIO_SOURCES}
    ${FLINT_BLE_SOURCES}
    src/services/BackgroundAgent.cpp src/services/BackgroundAgent.h
    src/localization/Localization.cpp src/localization/Localization.h
)
qt_add_executable(flint_flare src/main.cpp src/FlareApplication.h ${FLINT_APP_SOURCES})
target_include_directories(flint_flare PRIVATE src)
target_link_libraries(flint_flare PRIVATE flint_platform Qt6::Quick Qt6::QuickControls2 Qt6::SerialPort Qt6::Bluetooth Qt6::Widgets)
target_compile_definitions(flint_flare PRIVATE FLINT_FLARE_VERSION="${PROJECT_VERSION}")
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(flint_flare PRIVATE FLINT_BLUEZ_DBUS)
    target_link_libraries(flint_flare PRIVATE Qt6::DBus)
endif()
file(GLOB_RECURSE FLINT_QML CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" qml/*.qml)
foreach(qml_file IN LISTS FLINT_QML)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties(${qml_file} PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(flint_flare URI Flint.Flare VERSION 1.0 QML_FILES ${FLINT_QML})
file(GLOB FLINT_FACTORY CONFIGURE_DEPENDS ${FLINT_FACTORY_DIR}/*.ignit)
qt_add_resources(flint_flare factory PREFIX "/factory" BASE "${FLINT_FACTORY_DIR}" FILES ${FLINT_FACTORY})
qt_add_resources(flint_flare samples PREFIX "/samples" BASE "${FLINT_EXAMPLES_DIR}/pc-monitor" FILES ${FLINT_EXAMPLES_DIR}/pc-monitor/sample.ignit)
set_source_files_properties(tools/studio_draft.py PROPERTIES QT_RESOURCE_ALIAS tools/studio_draft.py)
set(FLINT_COMPILER_SOURCES ${FLINT_PLATFORM_DIR}/tools/compile_ignite.py ${FLINT_PLATFORM_DIR}/tools/build_package.py ${FLINT_PLATFORM_DIR}/tools/flim.py)
qt_add_resources(flint_flare studio_bridge PREFIX "/" FILES tools/studio_draft.py)
qt_add_resources(flint_flare compiler PREFIX "/sdk" BASE "${FLINT_PLATFORM_DIR}/tools" FILES ${FLINT_COMPILER_SOURCES})
file(GLOB FLINT_ICONS CONFIGURE_DEPENDS assets/icons/*.svg)
qt_add_resources(flint_flare icons PREFIX "/icons" BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons" FILES ${FLINT_ICONS})
file(GLOB FLINT_FONTS CONFIGURE_DEPENDS assets/fonts/*.ttf)
qt_add_resources(flint_flare fonts PREFIX "/fonts" BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts" FILES ${FLINT_FONTS})
file(GLOB_RECURSE FLINT_TRANSLATIONS CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" translations/*.json)
qt_add_resources(flint_flare translations PREFIX "/" FILES ${FLINT_TRANSLATIONS})
qt_add_shaders(flint_flare atmosphere PREFIX "/shaders" BASE "${CMAKE_CURRENT_SOURCE_DIR}/shaders" FILES shaders/atmosphere.frag shaders/accent.frag)
if(BUILD_TESTING)
    find_package(Qt6 6.5 REQUIRED COMPONENTS Test)
    qt_query_qml_module(flint_flare QMLDIR FLINT_APP_QMLDIR)
    set_source_files_properties("${FLINT_APP_QMLDIR}" PROPERTIES QT_RESOURCE_ALIAS qmldir)
endif()
if(BUILD_TESTING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_program(DBUS_DAEMON dbus-daemon REQUIRED)
    qt_add_executable(bluez_discovery_tests
        tests/bluez_discovery.cpp
        ${FLINT_BLE_SOURCES})
    target_include_directories(bluez_discovery_tests PRIVATE src)
    target_compile_definitions(bluez_discovery_tests PRIVATE FLINT_BLUEZ_DBUS)
    target_link_libraries(bluez_discovery_tests PRIVATE Qt6::Bluetooth Qt6::DBus)
    add_test(NAME bluez_discovery COMMAND bluez_discovery_tests "${DBUS_DAEMON}")
    add_test(NAME bluez_pairing COMMAND bluez_discovery_tests "${DBUS_DAEMON}" pairing)
    add_test(NAME bluez_gatt COMMAND bluez_discovery_tests "${DBUS_DAEMON}" gatt)
    set_tests_properties(bluez_discovery bluez_pairing bluez_gatt PROPERTIES TIMEOUT 35)

    # Exercise the production window and controllers without shipping test entry points.
    qt_add_executable(bluez_ui_tests tests/bluez_ui.cpp ${FLINT_APP_SOURCES})
    target_include_directories(bluez_ui_tests PRIVATE src)
    target_compile_definitions(bluez_ui_tests PRIVATE FLINT_BLUEZ_DBUS FLINT_FLARE_VERSION="${PROJECT_VERSION}")
    target_link_libraries(bluez_ui_tests PRIVATE Flint::Platform Qt6::Quick Qt6::QuickControls2
        Qt6::SerialPort Qt6::Bluetooth Qt6::Widgets Qt6::DBus Qt6::Test)
    qt_add_resources(bluez_ui_tests ui_qml PREFIX "/qt/qml/Flint/Flare" FILES ${FLINT_QML} "${FLINT_APP_QMLDIR}")
    qt_add_resources(bluez_ui_tests ui_translations PREFIX "/" FILES ${FLINT_TRANSLATIONS})
    qt_add_resources(bluez_ui_tests ui_icons PREFIX "/icons" BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons" FILES ${FLINT_ICONS})
    qt_add_resources(bluez_ui_tests ui_fonts PREFIX "/fonts" BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts" FILES ${FLINT_FONTS})
    qt_add_resources(bluez_ui_tests ui_factory PREFIX "/factory" BASE "${FLINT_FACTORY_DIR}" FILES ${FLINT_FACTORY})
    qt_add_shaders(bluez_ui_tests ui_atmosphere PREFIX "/shaders" BASE "${CMAKE_CURRENT_SOURCE_DIR}/shaders"
        FILES shaders/atmosphere.frag shaders/accent.frag)
    add_test(NAME bluez_ui COMMAND bluez_ui_tests "${DBUS_DAEMON}")
    add_test(NAME bluez_ui_animated COMMAND bluez_ui_tests "${DBUS_DAEMON}" animated)
    set(FLINT_BLUEZ_UI_TESTS bluez_ui bluez_ui_animated)
    option(FLINT_BLUEZ_GPU_TEST "Test animated Flare with accelerated Mesa GLX on a local display" OFF)
    if(FLINT_BLUEZ_GPU_TEST)
        add_test(NAME bluez_ui_gpu COMMAND bluez_ui_tests "${DBUS_DAEMON}" gpu)
        list(APPEND FLINT_BLUEZ_UI_TESTS bluez_ui_gpu)
    endif()
    set_tests_properties(${FLINT_BLUEZ_UI_TESTS} PROPERTIES TIMEOUT 60
        FAIL_REGULAR_EXPRESSION "Binding loop detected;ReferenceError:;TypeError:;Failed to create shader;Failed to deserialize QShader")
endif()

if(BUILD_TESTING)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(FLINT_BUDGET_PACKAGE "${CMAKE_CURRENT_BINARY_DIR}/memory-budget.ignit")
    add_custom_command(OUTPUT "${FLINT_BUDGET_PACKAGE}"
        COMMAND "${Python3_EXECUTABLE}" -B "${FLINT_PLATFORM_DIR}/tools/compile_ignite.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/memory-budget.json" "${FLINT_BUDGET_PACKAGE}"
        DEPENDS tests/memory-budget.json ${FLINT_COMPILER_SOURCES} VERBATIM)
    add_custom_target(flare_budget_package DEPENDS "${FLINT_BUDGET_PACKAGE}")
    qt_add_executable(timezone_tests
        tests/timezone.cpp
        src/localization/Localization.cpp src/localization/Localization.h
        src/platform_app/PlatformClient.cpp src/platform_app/PlatformClient.h
        src/platform_app/WatchTimeZone.cpp src/platform_app/WatchTimeZone.h
        ${FLINT_BLE_SOURCES})
    target_include_directories(timezone_tests PRIVATE src)
    target_link_libraries(timezone_tests PRIVATE Flint::Platform Qt6::Test Qt6::SerialPort Qt6::Bluetooth)
    target_compile_definitions(timezone_tests PRIVATE FLINT_FLARE_VERSION="${PROJECT_VERSION}")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(timezone_tests PRIVATE FLINT_BLUEZ_DBUS)
        target_link_libraries(timezone_tests PRIVATE Qt6::DBus)
    endif()
    qt_add_resources(timezone_tests timezone_translations PREFIX "/" FILES ${FLINT_TRANSLATIONS})
    qt_add_resources(timezone_tests timezone_factory PREFIX "/factory"
        BASE "${FLINT_FACTORY_DIR}" FILES ${FLINT_FACTORY})
    add_test(NAME timezone_sessions COMMAND timezone_tests)
    set_tests_properties(timezone_sessions PROPERTIES TIMEOUT 45)

    qt_add_executable(companion_tests
        tests/companion.cpp
        src/platform_app/IgniteHub.cpp src/platform_app/IgniteHub.h
        src/platform_app/PlatformClient.cpp src/platform_app/PlatformClient.h
        src/platform_app/CompanionService.cpp src/platform_app/CompanionService.h
        ${FLINT_BLE_SOURCES})
    target_include_directories(companion_tests PRIVATE src)
    target_link_libraries(companion_tests PRIVATE Flint::Platform Qt6::SerialPort Qt6::Bluetooth)
    add_dependencies(companion_tests flare_budget_package)
    target_compile_definitions(companion_tests PRIVATE FLINT_BUDGET_PACKAGE="${FLINT_BUDGET_PACKAGE}"
        FLINT_FLARE_VERSION="${PROJECT_VERSION}"
        FLINT_MONITOR_PACKAGE="${FLINT_EXAMPLES_DIR}/pc-monitor/sample.ignit")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(companion_tests PRIVATE FLINT_BLUEZ_DBUS)
        target_link_libraries(companion_tests PRIVATE Qt6::DBus)
    endif()
    qt_add_resources(companion_tests companion_factory PREFIX "/factory"
        BASE "${FLINT_FACTORY_DIR}" FILES ${FLINT_FACTORY})
    add_test(NAME companion_sessions COMMAND companion_tests)
    set_tests_properties(companion_sessions PROPERTIES TIMEOUT 30)
    add_subdirectory(tests)
    add_test(NAME desktop_offline COMMAND flint_flare --smoke)
    set_tests_properties(desktop_offline PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 25 FAIL_REGULAR_EXPRESSION "Binding loop detected")
endif()
set_target_properties(flint_flare PROPERTIES WIN32_EXECUTABLE TRUE MACOSX_BUNDLE TRUE MACOSX_BUNDLE_BUNDLE_NAME "Flint Flare" MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}" MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}" MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in" MACOSX_BUNDLE_GUI_IDENTIFIER "labs.deetech.flint.flare")
include(GNUInstallDirs)
install(TARGETS flint_flare BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
qt_generate_deploy_qml_app_script(TARGET flint_flare OUTPUT_SCRIPT deploy_script NO_UNSUPPORTED_PLATFORM_ERROR)
install(SCRIPT ${deploy_script})

install(FILES LICENSE NOTICE DESTINATION ${CMAKE_INSTALL_DATADIR}/FlintFlare)
install(DIRECTORY docs DESTINATION ${CMAKE_INSTALL_DATADIR}/FlintFlare
    FILES_MATCHING PATTERN "*.md" PATTERN "*.txt")
install(FILES assets/fonts/OFL.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/FlintFlare/third_party/Lato)

if(BUILD_TESTING AND FLINT_ENABLE_LUA)
    set(FLINT_CLOCK_PACKAGE "${CMAKE_CURRENT_BINARY_DIR}/clock-roles.ignit")
    add_custom_command(OUTPUT "${FLINT_CLOCK_PACKAGE}"
        COMMAND "${Python3_EXECUTABLE}" -B "${FLINT_PLATFORM_DIR}/tools/compile_ignite.py"
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/clock-roles.json" "${FLINT_CLOCK_PACKAGE}"
        DEPENDS tests/clock-roles.json ${FLINT_COMPILER_SOURCES} VERBATIM)
    qt_add_executable(preview_input_tests
        src/platform_app/DeviceDiagnostics.cpp src/platform_app/DeviceDiagnostics.h
        tests/preview_input.cpp "${FLINT_CLOCK_PACKAGE}"
        src/platform_app/BackgroundServices.cpp src/platform_app/BackgroundServices.h
        src/platform_app/WatchTimeZone.cpp src/platform_app/WatchTimeZone.h
        src/localization/Localization.cpp src/localization/Localization.h
        ${STUDIO_SOURCES}
        src/platform_app/IgniteHub.cpp src/platform_app/IgniteHub.h
        src/platform_app/PlatformClient.cpp src/platform_app/PlatformClient.h
        src/platform_app/Preview.cpp src/platform_app/Preview.h
        ${FLINT_BLE_SOURCES})
    target_include_directories(preview_input_tests PRIVATE src)
    target_link_libraries(preview_input_tests PRIVATE Flint::Platform
        Qt6::Quick Qt6::QuickControls2 Qt6::SerialPort Qt6::Bluetooth Qt6::Widgets Qt6::Test)
    add_dependencies(preview_input_tests flare_budget_package)
    target_compile_definitions(preview_input_tests PRIVATE
        FLINT_BUDGET_PACKAGE="${FLINT_BUDGET_PACKAGE}"
        FLINT_FLARE_VERSION="${PROJECT_VERSION}"
        FLINT_CLOCK_PACKAGE="${FLINT_CLOCK_PACKAGE}"
        FLINT_WORLD_CLOCK_PACKAGE="${FLINT_EXAMPLES_DIR}/world-clock/sample.ignit"
        FLINT_THERMOMETER_PACKAGE="${FLINT_EXAMPLES_DIR}/thermometer-service/sample.ignit"
        FLINT_NOTES_PACKAGE="${FLINT_EXAMPLES_DIR}/notes/sample.ignit"
        FLINT_DEVICE_INFO_PACKAGE="${FLINT_EXAMPLES_DIR}/device-info/sample.ignit"
        FLINT_COUNTER_PACKAGE="${FLINT_EXAMPLES_DIR}/counter/sample.ignit")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(preview_input_tests PRIVATE FLINT_BLUEZ_DBUS)
        target_link_libraries(preview_input_tests PRIVATE Qt6::DBus)
    endif()
    qt_add_resources(preview_input_tests preview_translations PREFIX "/" FILES ${FLINT_TRANSLATIONS})
    qt_add_resources(preview_input_tests test_factory PREFIX "/factory"
        BASE "${FLINT_FACTORY_DIR}" FILES ${FLINT_FACTORY})
    qt_add_resources(preview_input_tests preview_qml PREFIX "/qt/qml/Flint/Flare"
        FILES ${FLINT_QML} "${FLINT_APP_QMLDIR}")
    qt_add_resources(preview_input_tests preview_fixture PREFIX "/" FILES tests/preview_gestures.qml)
    qt_add_resources(preview_input_tests preview_icons PREFIX "/icons"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons" FILES ${FLINT_ICONS})
    qt_add_resources(preview_input_tests preview_fonts PREFIX "/fonts"
        BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts" FILES ${FLINT_FONTS})
    foreach(suite IN ITEMS metrics navigation world_clock device_info notes hub application_api)
        add_test(NAME preview_${suite} COMMAND preview_input_tests --suite ${suite})
    endforeach()
    add_test(NAME preview_diagnostics COMMAND preview_input_tests --suite diagnostics --simulator-only)
    set_tests_properties(preview_metrics preview_navigation preview_world_clock preview_device_info
        preview_notes preview_hub
        preview_diagnostics preview_application_api PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 15)
endif()

if(BUILD_TESTING)
    qt_add_executable(studio_canvas_tests tests/studio_canvas.cpp tests/studio_quit.cpp
        src/FlareApplication.h ${STUDIO_SOURCES}
        src/services/BackgroundAgent.cpp src/services/BackgroundAgent.h
        src/localization/Localization.cpp src/localization/Localization.h)
    target_include_directories(studio_canvas_tests PRIVATE src)
    target_link_libraries(studio_canvas_tests PRIVATE Qt6::Widgets Flint::Platform Qt6::Quick Qt6::QuickControls2 Qt6::Test)
    # A native Windows path in a C++ string literal would turn backslashes into escapes.
    file(TO_CMAKE_PATH "${Python3_EXECUTABLE}" studio_python)
    target_compile_definitions(studio_canvas_tests PRIVATE
        HELLO_PROJECT="${FLINT_PLATFORM_DIR}/examples/hello-world/project.json"
        STUDIO_PYTHON="${studio_python}")
    qt_add_resources(studio_canvas_tests canvas_compiler PREFIX "/sdk" BASE "${FLINT_PLATFORM_DIR}/tools" FILES ${FLINT_COMPILER_SOURCES})
    qt_add_resources(studio_canvas_tests canvas_bridge PREFIX "/" FILES tools/studio_draft.py ${FLINT_TRANSLATIONS})
    qt_add_resources(studio_canvas_tests canvas_qml PREFIX "/qt/qml/Flint/Flare" FILES ${FLINT_QML} "${FLINT_APP_QMLDIR}")
    qt_add_resources(studio_canvas_tests canvas_fonts PREFIX "/fonts" BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts" FILES ${FLINT_FONTS})
    qt_add_resources(studio_canvas_tests canvas_icons PREFIX "/icons" BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons" FILES ${FLINT_ICONS})
    add_test(NAME studio_canvas COMMAND studio_canvas_tests)
    foreach(scenario IN ITEMS save discard clean inflight)
        add_test(NAME studio_quit_${scenario} COMMAND studio_canvas_tests --quit ${scenario})
    endforeach()
    set_tests_properties(studio_canvas studio_quit_save studio_quit_discard studio_quit_clean studio_quit_inflight PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 35)

    qt_add_executable(studio_resource_tests tests/studio_resources.cpp
        ${STUDIO_SOURCES})
    target_include_directories(studio_resource_tests PRIVATE src)
    target_link_libraries(studio_resource_tests PRIVATE Flint::Platform Qt6::Gui)
    qt_add_resources(studio_resource_tests test_bridge PREFIX "/" FILES tools/studio_draft.py)
    qt_add_resources(studio_resource_tests studio_compiler PREFIX "/sdk"
        BASE "${FLINT_PLATFORM_DIR}/tools" FILES ${FLINT_COMPILER_SOURCES})
    add_test(NAME studio_icon_resources COMMAND studio_resource_tests
        "${FLINT_PLATFORM_DIR}/examples/icons/project.json")
    set_tests_properties(studio_icon_resources PROPERTIES TIMEOUT 20)
endif()

if(BUILD_TESTING)
    qt_add_executable(flare_sensor_tests tests/sensors.cpp
        src/platform_app/Sensors.cpp src/platform_app/Sensors.h
        src/platform_app/PlatformClient.cpp src/platform_app/PlatformClient.h
        ${FLINT_BLE_SOURCES})
    target_include_directories(flare_sensor_tests PRIVATE src)
    target_link_libraries(flare_sensor_tests PRIVATE Flint::Platform Qt6::SerialPort Qt6::Bluetooth)
    target_compile_definitions(flare_sensor_tests PRIVATE FLINT_FLARE_VERSION="${PROJECT_VERSION}")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(flare_sensor_tests PRIVATE FLINT_BLUEZ_DBUS)
        target_link_libraries(flare_sensor_tests PRIVATE Qt6::DBus)
    endif()
    qt_add_resources(flare_sensor_tests sensor_factory PREFIX "/factory"
        BASE "${FLINT_FACTORY_DIR}" FILES ${FLINT_FACTORY})
    add_test(NAME sensor_sessions COMMAND flare_sensor_tests)
    set_tests_properties(sensor_sessions PROPERTIES TIMEOUT 30)
endif()

if(BUILD_TESTING AND FLINT_ENABLE_LUA)
    qt_add_executable(background_service_tests tests/background_services.cpp
        src/platform_app/BackgroundServices.cpp src/platform_app/BackgroundServices.h
        src/platform_app/IgniteHub.cpp src/platform_app/IgniteHub.h
        src/platform_app/PlatformClient.cpp src/platform_app/PlatformClient.h
        ${FLINT_BLE_SOURCES})
    target_include_directories(background_service_tests PRIVATE src)
    target_link_libraries(background_service_tests PRIVATE Flint::Platform Qt6::SerialPort Qt6::Bluetooth)
    target_compile_definitions(background_service_tests PRIVATE FLINT_FLARE_VERSION="${PROJECT_VERSION}"
        FLINT_THERMOMETER_PACKAGE="${FLINT_EXAMPLES_DIR}/thermometer-service/sample.ignit")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(background_service_tests PRIVATE FLINT_BLUEZ_DBUS)
        target_link_libraries(background_service_tests PRIVATE Qt6::DBus)
    endif()
    qt_add_resources(background_service_tests background_factory PREFIX "/factory"
        BASE "${FLINT_FACTORY_DIR}" FILES ${FLINT_FACTORY})
    add_test(NAME background_service_sessions COMMAND background_service_tests)
    set_tests_properties(background_service_sessions PROPERTIES TIMEOUT 45)
    add_test(NAME background_service_ui COMMAND flint_flare --smoke
        --background-package "${FLINT_EXAMPLES_DIR}/thermometer-service/sample.ignit"
        --capture "${CMAKE_CURRENT_BINARY_DIR}/background-services.png")
    set_tests_properties(background_service_ui PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 25
        FAIL_REGULAR_EXPRESSION "Binding loop detected")
endif()
