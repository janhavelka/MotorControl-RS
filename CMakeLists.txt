cmake_minimum_required(VERSION 3.16)

set(MOTORCONTROLRS_SOURCES
    "src/Units.cpp"
    "src/Axis.cpp"
    "src/Traffic.cpp"
    "src/Discovery.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Discovery.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Reads.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Actions.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Position.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Segments.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Settings.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Persistence.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Communication.cpp"
    "src/profiles/lichuan_lc57bk_rs485/NativeSettings.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Homing.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Velocity.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Codec.cpp"
    "src/profiles/lichuan_lc57bk_rs485/Registers.cpp"
    "src/profiles/lichuan_tl57_rs485/Discovery.cpp"
    "src/profiles/lichuan_tl57_rs485/Velocity.cpp"
    "src/profiles/lichuan_tl57_rs485/Position.cpp"
    "src/profiles/lichuan_tl57_rs485/Actions.cpp"
    "src/profiles/lichuan_tl57_rs485/Reads.cpp"
    "src/profiles/lichuan_tl57_rs485/Codec.cpp"
    "src/profiles/ess_rs/Discovery.cpp"
    "src/profiles/ess_rs/Traffic.cpp"
    "src/profiles/ess_rs/Registers.cpp"
    "src/profiles/ess_rs/Codec.cpp"
    "src/profiles/ess_rs/Reads.cpp"
    "src/profiles/ess_rs/Actions.cpp"
    "src/profiles/ess_rs/Position.cpp"
    "src/profiles/ess_rs/Velocity.cpp"
    "src/profiles/ess_rs/DriverSettings.cpp"
    "src/profiles/ess_rs/Segments.cpp"
    "src/profiles/ess_rs/ControlSettings.cpp"
    "src/profiles/ess_rs/Tuning.cpp"
    "src/profiles/ess_rs/Homing.cpp"
    "src/profiles/ess_rs/Communication.cpp"
    "src/profiles/ess_rs/Persistence.cpp"
    "src/profiles/ess_rs/InputStart.cpp")

# ESP-IDF component consumption requires no Arduino or FieldCore dependency.
if(COMMAND idf_component_register)
    list(TRANSFORM MOTORCONTROLRS_SOURCES PREPEND "${CMAKE_CURRENT_LIST_DIR}/")
    idf_component_register(SRCS ${MOTORCONTROLRS_SOURCES}
        INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}/include")
    target_compile_features(${COMPONENT_LIB} PUBLIC cxx_std_11)
    return()
endif()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/library.json" MOTORCONTROLRS_METADATA)
string(REGEX MATCH "\"version\"[ \t\r\n]*:[ \t\r\n]*\"([0-9]+\\.[0-9]+\\.[0-9]+)\"" MOTORCONTROLRS_VERSION_MATCH "${MOTORCONTROLRS_METADATA}")
if(NOT MOTORCONTROLRS_VERSION_MATCH)
    message(FATAL_ERROR "library.json must contain a semantic version")
endif()
project(MotorControlRS VERSION ${CMAKE_MATCH_1} LANGUAGES CXX)
include(GNUInstallDirs)
add_library(MotorControlRS STATIC ${MOTORCONTROLRS_SOURCES})
add_library(MotorControlRS::MotorControlRS ALIAS MotorControlRS)
target_include_directories(MotorControlRS PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>)
target_compile_features(MotorControlRS PUBLIC cxx_std_11)
set_target_properties(MotorControlRS PROPERTIES
    CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
if(MSVC)
    target_compile_options(MotorControlRS PRIVATE /W4)
else()
    target_compile_options(MotorControlRS PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/units_preview/main.cpp")
        add_executable(units_preview examples/units_preview/main.cpp)
        target_link_libraries(units_preview PRIVATE MotorControlRS)
    endif()
    include(CTest)
    # Distributed source packages contain the core; repository tests stay here.
    if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/test")
        foreach(suite tl57_velocity tl57_position tl57_actions tl57_reads tl57_discovery tl57_codec bench_io stop_path_app qualification_routes_app human_console console_text debug_session discovery discovery_app discovery_console persistence persistence_console persistence_app traffic motion_profile_app position_start_speed_app homing_auxiliary_app communication communication_console communication_app commissioning_owner units axis registers codec tl57_app lc57_app lc57_scan lc57_segments lc57_settings lc57_homing lc57_motor_settings lc57_tuning lc57_io lc57_protection lc57_persistence lc57_communication lc57_discovery lc57_owner lc57_access lc57_codec lc57_registers lc57_reads lc57_actions lc57_position lc57_velocity reads actions position position_command position_interrupt velocity homing driver_settings segments control_settings control_app tuning tuning_app host_app host_console io io_app io_qualification_app driver_app home_app runner bus_owner bus_scheduling probe_console esp32_uart probe_app probe_app_monitor_control move_app group_app position_interrupt_app position_limits_app simple_motion_app velocity_app capture_service fixture_wiring fixture_wiring_app connected_setters_app input_start input_start_app paired_values_app)
            add_executable(${suite}_test "test/${suite}_test.cpp")
            target_link_libraries(${suite}_test PRIVATE MotorControlRS)
            set_target_properties(${suite}_test PROPERTIES
                CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
            # These small standalone tests use assert; keep them active in Release.
            if(MSVC)
                target_compile_options(${suite}_test PRIVATE /UNDEBUG)
            else()
                target_compile_options(${suite}_test PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic)
            endif()
            add_test(NAME ${suite} COMMAND ${suite}_test)
        endforeach()
        # Link the full codec fixture without the descriptive register catalogue.
        add_executable(codec_independent_test test/codec_test.cpp src/profiles/ess_rs/Codec.cpp)
        target_include_directories(codec_independent_test PRIVATE include)
        set_target_properties(codec_independent_test PROPERTIES
            CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
        if(MSVC)
            target_compile_options(codec_independent_test PRIVATE /UNDEBUG /W4)
        else()
            target_compile_options(codec_independent_test PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic)
        endif()
        add_test(NAME codec_independent COMMAND codec_independent_test)
        # Keep source membership explicit while grouping identical fixture
        # dependencies so console/owner edits stay consistent within each group.
        set(PROBE_CONSOLE_SOURCES
            examples/probe_cli/ProbeConsole.cpp examples/probe_cli/Lc57Console.cpp examples/probe_cli/Tl57Console.cpp
            examples/probe_cli/ConsoleTraffic.cpp examples/common/Lc57RtuValidator.cpp examples/common/Tl57RtuValidator.cpp)
        foreach(suite human_console probe_console host_console communication_console debug_session
                      discovery_console persistence_console bench_io)
            target_sources(${suite}_test PRIVATE ${PROBE_CONSOLE_SOURCES}
                examples/probe_cli/HomeConsoleParser.cpp examples/probe_cli/HomeConsoleFormat.cpp
                examples/probe_cli/ConsoleText.cpp examples/common/RtuRunner.cpp)
        endforeach()
        target_sources(debug_session_test PRIVATE examples/probe_cli/DebugSession.cpp)
        # The ESP32 bench fixture adapter on its own minimal SDK fakes.
        target_sources(bench_io_test PRIVATE examples/common/Esp32BenchIo.cpp)
        target_include_directories(bench_io_test PRIVATE test/fakes/bench_io)
        target_sources(console_text_test PRIVATE examples/probe_cli/ConsoleText.cpp)
        foreach(suite traffic runner)
            target_sources(${suite}_test PRIVATE examples/common/RtuRunner.cpp)
        endforeach()
        target_sources(tl57_discovery_test PRIVATE examples/common/Tl57RtuValidator.cpp)
        target_sources(lc57_owner_test PRIVATE examples/common/Lc57RtuValidator.cpp)
        foreach(suite bus_owner bus_scheduling commissioning_owner lc57_owner)
            target_sources(${suite}_test PRIVATE examples/common/RtuRunner.cpp
                examples/common/RtuBusOwner.cpp examples/common/EssRtuValidator.cpp)
        endforeach()
        foreach(suite tl57_app lc57_app lc57_scan lc57_segments lc57_settings lc57_homing lc57_motor_settings lc57_tuning lc57_io lc57_protection lc57_persistence lc57_communication discovery_app persistence_app communication_app)
            target_sources(${suite}_test PRIVATE ${PROBE_CONSOLE_SOURCES}
                examples/probe_cli/HomeConsoleParser.cpp examples/probe_cli/HomeConsoleFormat.cpp
                examples/probe_cli/ConsoleText.cpp examples/common/RtuBusOwner.cpp
                examples/common/EssRtuValidator.cpp)
        endforeach()
        foreach(suite tl57_app lc57_app lc57_scan lc57_segments lc57_settings lc57_homing lc57_motor_settings lc57_tuning lc57_io lc57_protection lc57_persistence lc57_communication discovery_app persistence_app motion_profile_app position_start_speed_app homing_auxiliary_app communication_app esp32_uart probe_app probe_app_monitor_control move_app group_app position_interrupt_app position_limits_app simple_motion_app velocity_app driver_app home_app stop_path_app qualification_routes_app io_app io_qualification_app control_app tuning_app host_app capture_service fixture_wiring_app connected_setters_app input_start_app paired_values_app)
            target_sources(${suite}_test PRIVATE examples/common/Esp32S3Uart.cpp examples/common/RtuRunner.cpp
                test/fakes/esp32_uart/FakeEsp.cpp)
            target_include_directories(${suite}_test PRIVATE test/fakes/esp32_uart)
            target_compile_definitions(${suite}_test PRIVATE CONFIG_IDF_TARGET_ESP32S3=1)
        endforeach()
        foreach(suite tl57_app lc57_app lc57_scan lc57_segments lc57_settings lc57_homing lc57_motor_settings lc57_tuning lc57_io lc57_protection lc57_persistence lc57_communication discovery_app persistence_app motion_profile_app position_start_speed_app homing_auxiliary_app communication_app probe_app probe_app_monitor_control move_app group_app position_interrupt_app position_limits_app simple_motion_app velocity_app driver_app home_app stop_path_app qualification_routes_app io_app io_qualification_app control_app tuning_app host_app fixture_wiring_app connected_setters_app input_start_app paired_values_app)
            target_sources(${suite}_test PRIVATE test/fakes/esp32_uart/FakeUsb.cpp
                examples/probe_cli/DebugSession.cpp)
        endforeach()
        foreach(suite probe_app probe_app_monitor_control move_app group_app position_interrupt_app position_limits_app simple_motion_app
                      motion_profile_app position_start_speed_app homing_auxiliary_app velocity_app driver_app control_app
                      host_app tuning_app io_app io_qualification_app home_app stop_path_app qualification_routes_app fixture_wiring_app connected_setters_app input_start_app paired_values_app)
            target_sources(${suite}_test PRIVATE ${PROBE_CONSOLE_SOURCES}
                examples/probe_cli/HomeConsoleParser.cpp examples/probe_cli/HomeConsoleFormat.cpp
                examples/probe_cli/ConsoleText.cpp examples/common/RtuBusOwner.cpp
                examples/common/EssRtuValidator.cpp)
        endforeach()
        add_executable(probe_app_load_test test/probe_app_test.cpp
            examples/probe_cli/DebugSession.cpp
            ${PROBE_CONSOLE_SOURCES} examples/probe_cli/ConsoleText.cpp examples/probe_cli/Esp32Load.cpp
            examples/probe_cli/HomeConsoleParser.cpp examples/probe_cli/HomeConsoleFormat.cpp
            examples/common/RtuRunner.cpp examples/common/RtuBusOwner.cpp
            examples/common/EssRtuValidator.cpp examples/common/Esp32S3Uart.cpp
            test/fakes/esp32_uart/FakeEsp.cpp)
        target_sources(probe_app_load_test PRIVATE test/fakes/esp32_uart/FakeUsb.cpp)
        target_link_libraries(probe_app_load_test PRIVATE MotorControlRS)
        set_target_properties(probe_app_load_test PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
        target_include_directories(probe_app_load_test PRIVATE test/fakes/esp32_uart)
        target_compile_definitions(probe_app_load_test PRIVATE CONFIG_IDF_TARGET_ESP32S3=1
            MOTORCONTROLRS_LOAD_FIXTURE=1 MOTORCONTROLRS_TIMER_CAPTURE=1)
        if(MSVC)
            target_compile_options(probe_app_load_test PRIVATE /UNDEBUG)
        else()
            target_compile_options(probe_app_load_test PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic)
        endif()
        add_test(NAME probe_app_load COMMAND probe_app_load_test)
        add_executable(idf_app_test test/idf_app_test.cpp
            examples/probe_cli/DebugSession.cpp
            ${PROBE_CONSOLE_SOURCES} examples/probe_cli/ConsoleText.cpp examples/probe_cli/Esp32Load.cpp
            examples/probe_cli/HomeConsoleParser.cpp examples/probe_cli/HomeConsoleFormat.cpp
            examples/common/RtuRunner.cpp examples/common/RtuBusOwner.cpp
            examples/common/EssRtuValidator.cpp examples/common/Esp32S3Uart.cpp
            test/fakes/esp32_uart/FakeEsp.cpp test/fakes/esp32_uart/FakeUsb.cpp)
        target_link_libraries(idf_app_test PRIVATE MotorControlRS)
        target_include_directories(idf_app_test PRIVATE test/fakes/esp32_uart examples/probe_cli)
        target_compile_definitions(idf_app_test PRIVATE CONFIG_IDF_TARGET_ESP32S3=1
            MOTORCONTROLRS_LOAD_FIXTURE=1 MOTORCONTROLRS_TIMER_CAPTURE=1)
        set_target_properties(idf_app_test PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
        if(MSVC)
            target_compile_options(idf_app_test PRIVATE /UNDEBUG /W4)
        else()
            target_compile_options(idf_app_test PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic)
        endif()
        add_test(NAME idf_app COMMAND idf_app_test)
        # Reuse identical operation/failure assertions with both framework startup adapters.
        foreach(suite tl57_app lc57_app lc57_scan lc57_segments lc57_settings lc57_homing lc57_motor_settings lc57_tuning lc57_io lc57_protection lc57_persistence lc57_communication move_app group_app position_interrupt_app simple_motion_app control_app velocity_app home_app motion_profile_app position_start_speed_app homing_auxiliary_app stop_path_app io_qualification_app fixture_wiring_app connected_setters_app input_start_app)
            add_executable(idf_${suite}_test test/${suite}_test.cpp
                examples/probe_cli/DebugSession.cpp
                ${PROBE_CONSOLE_SOURCES} examples/probe_cli/ConsoleText.cpp
                examples/probe_cli/HomeConsoleParser.cpp examples/probe_cli/HomeConsoleFormat.cpp
                examples/common/RtuRunner.cpp examples/common/RtuBusOwner.cpp
                examples/common/EssRtuValidator.cpp examples/common/Esp32S3Uart.cpp
                test/fakes/esp32_uart/FakeEsp.cpp test/fakes/esp32_uart/FakeUsb.cpp)
            target_link_libraries(idf_${suite}_test PRIVATE MotorControlRS)
            target_include_directories(idf_${suite}_test PRIVATE test/fakes/esp32_uart examples/probe_cli)
            target_compile_definitions(idf_${suite}_test PRIVATE CONFIG_IDF_TARGET_ESP32S3=1 MOTORCONTROLRS_TEST_IDF=1)
            set_target_properties(idf_${suite}_test PROPERTIES CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
            if(MSVC)
                target_compile_options(idf_${suite}_test PRIVATE /UNDEBUG /W4)
            else()
                target_compile_options(idf_${suite}_test PRIVATE -UNDEBUG -Wall -Wextra -Wpedantic)
            endif()
            add_test(NAME idf_${suite} COMMAND idf_${suite}_test)
        endforeach()
        foreach(target input_start_app_test idf_input_start_app_test)
            target_compile_definitions(${target} PRIVATE
                MOTORCONTROLRS_LINE_ISOLATION_CASES="${CMAKE_CURRENT_SOURCE_DIR}/test/line_isolation_cases.json")
        endforeach()
        if(TARGET units_preview)
            add_test(NAME units_preview COMMAND units_preview)
        endif()
        find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
        if(Python3_Interpreter_FOUND)
            add_test(NAME idf_config COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/idf_config_test.py
                ${CMAKE_CXX_COMPILER} ${CMAKE_CXX_COMPILER_ID})
            add_test(NAME bench_scenarios COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_scenarios_test.py)
            add_test(NAME bench_switch COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_switch_test.py)
            add_test(NAME bench_pt COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_pt_test.py)
            add_test(NAME bench_velocity COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_velocity_test.py)
            add_test(NAME bench_tuning COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_tuning_test.py)
            add_test(NAME bench_alarms COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_alarms_test.py)
            add_test(NAME bench_persistence COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_persistence_test.py)
            add_test(NAME bench_records COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_records_test.py)
            add_test(NAME bench_outputs COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_outputs_test.py)
            add_test(NAME bench_stress COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_stress_test.py)
            add_test(NAME coverage_matrix COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/coverage_matrix_test.py)
            add_test(NAME bench_soak_wired COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_soak_wired_test.py)
            add_test(NAME bench_link COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_link_test.py)
            add_test(NAME bench_multi COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_multi_test.py)
            add_test(NAME motion_campaign COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/motion_campaign_test.py)
            add_test(NAME communication_harness COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/communication_harness_test.py)
            add_test(NAME discovery_harness COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/discovery_harness_test.py $<TARGET_FILE:discovery_console_test>)
            add_test(NAME persistence_harness COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/persistence_harness_test.py)
            add_test(NAME version_generated COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_version.py check)
            add_test(NAME registers_generated COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_ess_registers.py --check)
            add_test(NAME lc57_registers_generated COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/generate_lc57_registers.py --check)
            add_test(NAME register_gaps COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/generator_test.py)
            add_test(NAME bench_probe COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/bench_probe_test.py
                --position-interrupt-fixtures $<TARGET_FILE:position_interrupt_app_test>
                  $<TARGET_FILE:idf_position_interrupt_app_test>
                  --stop-recovery-fixtures $<TARGET_FILE:stop_path_app_test> $<TARGET_FILE:idf_stop_path_app_test>
                  $<TARGET_FILE:velocity_app_test> $<TARGET_FILE:idf_velocity_app_test>
                  --profile-stage-fixtures $<TARGET_FILE:motion_profile_app_test> $<TARGET_FILE:idf_motion_profile_app_test>
                  --group-member-fixtures $<TARGET_FILE:group_app_test> $<TARGET_FILE:idf_group_app_test>)
            add_test(NAME tl57_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/tl57_console_parity_test.py
                $<TARGET_FILE:tl57_app_test> $<TARGET_FILE:idf_tl57_app_test>)
            add_test(NAME lc57_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/lc57_console_parity_test.py
                $<TARGET_FILE:lc57_app_test> $<TARGET_FILE:idf_lc57_app_test>
                $<TARGET_FILE:lc57_segments_test> $<TARGET_FILE:idf_lc57_segments_test>
                $<TARGET_FILE:lc57_settings_test> $<TARGET_FILE:idf_lc57_settings_test>
                $<TARGET_FILE:lc57_homing_test> $<TARGET_FILE:idf_lc57_homing_test>
                $<TARGET_FILE:lc57_motor_settings_test> $<TARGET_FILE:idf_lc57_motor_settings_test>
                $<TARGET_FILE:lc57_tuning_test> $<TARGET_FILE:idf_lc57_tuning_test>
                $<TARGET_FILE:lc57_io_test> $<TARGET_FILE:idf_lc57_io_test>
                $<TARGET_FILE:lc57_protection_test> $<TARGET_FILE:idf_lc57_protection_test>
                $<TARGET_FILE:lc57_persistence_test> $<TARGET_FILE:idf_lc57_persistence_test>
                $<TARGET_FILE:lc57_communication_test> $<TARGET_FILE:idf_lc57_communication_test>
                $<TARGET_FILE:lc57_scan_test> $<TARGET_FILE:idf_lc57_scan_test>)
            add_test(NAME stop_input_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/stop_input_parity_test.py
                $<TARGET_FILE:move_app_test> $<TARGET_FILE:idf_move_app_test>
                $<TARGET_FILE:velocity_app_test> $<TARGET_FILE:idf_velocity_app_test>)
            add_test(NAME input_start_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/input_start_console_parity_test.py
                $<TARGET_FILE:probe_console_test>)
            add_test(NAME velocity_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/velocity_console_parity_test.py
                $<TARGET_FILE:probe_console_test> $<TARGET_FILE:velocity_app_test> $<TARGET_FILE:idf_velocity_app_test>)
            add_test(NAME io_transport COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/io_transport_test.py)
            add_test(NAME segment_console_parity COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/segment_console_parity_test.py $<TARGET_FILE:probe_console_test>)
            add_test(NAME control_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/control_console_parity_test.py
                $<TARGET_FILE:probe_console_test>)
            add_test(NAME tuning_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/tuning_console_parity_test.py
                $<TARGET_FILE:probe_console_test>)
            add_test(NAME io_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/io_console_parity_test.py
                $<TARGET_FILE:probe_console_test>)
            add_test(NAME driver_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/driver_console_parity_test.py
                $<TARGET_FILE:probe_console_test> $<TARGET_FILE:position_start_speed_app_test> $<TARGET_FILE:homing_auxiliary_app_test>)
            add_test(NAME home_console_parity COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/home_console_parity_test.py
                $<TARGET_FILE:probe_console_test> $<TARGET_FILE:home_app_test> $<TARGET_FILE:idf_home_app_test>)
            add_test(NAME operations_inventory COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_ess_operations.py)
            add_test(NAME operations_inventory_failures COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/operations_inventory_test.py)
            add_test(NAME lc57_operations_inventory COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_lc57_operations.py)
            add_test(NAME lc57_inventory_failures COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/test/lc57_inventory_test.py)
            add_test(NAME repository_checks COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_repository.py)
            add_test(NAME repository_check_failures COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/repository_check_test.py)
            add_test(NAME lichuan_reference_failures COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/lichuan_reference_test.py)
            add_test(NAME promptset_check COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_promptset.py
                ${CMAKE_CURRENT_SOURCE_DIR}/docs/prompts/ess_wired_bench)
            add_test(NAME promptset_check_failures COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/promptset_check_test.py)
            add_test(NAME verification_failures COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test/verification_test.py)
        endif()
    endif()
endif()

include(CMakePackageConfigHelpers)
write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/MotorControlRSConfigVersion.cmake"
    VERSION ${PROJECT_VERSION} COMPATIBILITY SameMinorVersion)
install(TARGETS MotorControlRS EXPORT MotorControlRSTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
install(DIRECTORY include/MotorControlRS DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT MotorControlRSTargets FILE MotorControlRSConfig.cmake
    NAMESPACE MotorControlRS:: DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/MotorControlRS)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/MotorControlRSConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/MotorControlRS)
