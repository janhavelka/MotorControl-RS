set(EXAMPLES "${CMAKE_CURRENT_LIST_DIR}/../..")
idf_component_register(
    SRCS "main.cpp" "IdfPlatform.cpp"
        "${EXAMPLES}/probe_cli/Esp32UsbConsole.cpp"
        "${EXAMPLES}/probe_cli/ProbeApp.cpp"
        "${EXAMPLES}/probe_cli/DebugSession.cpp"
        "${EXAMPLES}/probe_cli/ProbeConsole.cpp"
        "${EXAMPLES}/probe_cli/Lc57Console.cpp"
        "${EXAMPLES}/probe_cli/Tl57Console.cpp"
        "${EXAMPLES}/probe_cli/ConsoleTraffic.cpp"
        "${EXAMPLES}/common/Lc57RtuValidator.cpp"
        "${EXAMPLES}/common/Tl57RtuValidator.cpp"
        "${EXAMPLES}/probe_cli/HomeConsoleParser.cpp"
        "${EXAMPLES}/probe_cli/HomeConsoleFormat.cpp"
        "${EXAMPLES}/probe_cli/ConsoleText.cpp"
        "${EXAMPLES}/probe_cli/Esp32Load.cpp"
        "${EXAMPLES}/common/RtuRunner.cpp"
        "${EXAMPLES}/common/RtuBusOwner.cpp"
        "${EXAMPLES}/common/EssRtuValidator.cpp"
        "${EXAMPLES}/common/Esp32S3Uart.cpp"
        "${EXAMPLES}/common/Esp32BenchIo.cpp"
    INCLUDE_DIRS "${EXAMPLES}/probe_cli" "${EXAMPLES}/common"
    REQUIRES MotorControlRS esp_driver_uart esp_driver_gpio esp_driver_gptimer
        esp_driver_usb_serial_jtag esp_timer esp_hw_support esp_psram spi_flash espcoredump)
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    MOTORCONTROLRS_LOAD_FIXTURE=1 MOTORCONTROLRS_TIMER_CAPTURE=1)
# Measurement image only (wired bench 19 E1), in its own build folder:
# idf.py -B <folder> -D MOTORCONTROLRS_ENABLE_WAIT_MS=200 build. The value stays in
# that folder's CMake cache; main.cpp checks the range.
if(DEFINED MOTORCONTROLRS_ENABLE_WAIT_MS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE MOTORCONTROLRS_ENABLE_WAIT_MS=${MOTORCONTROLRS_ENABLE_WAIT_MS})
endif()
