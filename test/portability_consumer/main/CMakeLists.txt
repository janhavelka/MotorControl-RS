set(EXAMPLES "${CMAKE_CURRENT_LIST_DIR}/../../../examples")
idf_component_register(
    SRCS "../main.cpp"
        "${EXAMPLES}/common/RtuRunner.cpp"
        "${EXAMPLES}/common/RtuBusOwner.cpp"
        "${EXAMPLES}/common/EssRtuValidator.cpp"
        "${EXAMPLES}/probe_cli/ProbeConsole.cpp"
        "${EXAMPLES}/probe_cli/Lc57Console.cpp"
        "${EXAMPLES}/probe_cli/Tl57Console.cpp"
        "${EXAMPLES}/probe_cli/ConsoleTraffic.cpp"
        "${EXAMPLES}/common/Lc57RtuValidator.cpp"
        "${EXAMPLES}/common/Tl57RtuValidator.cpp"
        "${EXAMPLES}/probe_cli/DebugSession.cpp"
        "${EXAMPLES}/probe_cli/HomeConsoleParser.cpp"
        "${EXAMPLES}/probe_cli/HomeConsoleFormat.cpp"
        "${EXAMPLES}/probe_cli/ConsoleText.cpp"
    REQUIRES MotorControlRS)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_11)
