# Keep this executable's generated QML resources in a separate binary directory.
# Both targets use Flint.Flare, so Qt names their module resource qmake_Flint_Flare.
find_package(Qt6 6.5 REQUIRED COMPONENTS QuickTest)
qt_add_executable(usb_port_tests usb_ports.cpp)
target_link_libraries(usb_port_tests PRIVATE Qt6::QuickTest Qt6::QuickControls2)
set(USB_TEST_QML
    ../qml/Theme.qml
    ../qml/components/AppButton.qml
    ../qml/components/AppCard.qml
    ../qml/components/AppComboBox.qml
    ../qml/components/AppIcon.qml
    ../qml/components/AppSwitch.qml
    ../qml/components/AppTextField.qml
    ../qml/components/Caption.qml
    ../qml/components/TimeSyncFeedback.qml
    ../qml/components/MetalSurface.qml
    ../qml/features/settings/WatchControls.qml
    ../qml/features/settings/PowerProfileCard.qml
    ../qml/components/HeroAtmosphere.qml
    ../qml/features/device/DeviceHero.qml
    ../qml/features/device/ConnectionCard.qml)
foreach(qml_file IN LISTS USB_TEST_QML)
    get_filename_component(qml_name "${qml_file}" NAME)
    set_source_files_properties(${qml_file} PROPERTIES QT_RESOURCE_ALIAS "${qml_name}")
endforeach()
set_source_files_properties(../qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(usb_port_tests URI Flint.Flare VERSION 1.0
    NO_CACHEGEN NO_LINT QML_FILES ${USB_TEST_QML})
qt_add_resources(usb_port_tests usb_test_icons PREFIX "/icons"
    BASE "${PROJECT_SOURCE_DIR}/assets/icons" FILES ${FLINT_ICONS})
qt_add_resources(usb_port_tests usb_test_fonts PREFIX "/fonts"
    BASE "${PROJECT_SOURCE_DIR}/assets/fonts" FILES ${FLINT_FONTS})
add_test(NAME usb_port_picker COMMAND usb_port_tests
    -input "${CMAKE_CURRENT_SOURCE_DIR}/tst_usb_ports.qml")
# These isolated QML cases share an offscreen Qt Quick Test runner.
add_test(NAME power_profile_ui COMMAND usb_port_tests
    -input "${CMAKE_CURRENT_SOURCE_DIR}/tst_power_profile.qml")
add_test(NAME sync_history_ui COMMAND usb_port_tests
    -input "${CMAKE_CURRENT_SOURCE_DIR}/tst_sync_history.qml")
set_tests_properties(usb_port_picker power_profile_ui sync_history_ui PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 20)
