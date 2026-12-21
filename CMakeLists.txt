cmake_minimum_required(VERSION 3.20)
project(greenhouse_lora VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
add_library(greenhouse_lora STATIC src/core.cpp src/frames.cpp src/stream.cpp src/window.cpp src/routing.cpp
    src/reports.cpp src/transactions.cpp src/dispatch.cpp src/recovery.cpp src/snapshot.cpp src/aead.cpp src/samples.cpp
    src/time_sync.cpp src/ewm22m.cpp)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
target_link_libraries(greenhouse_lora PRIVATE OpenSSL::Crypto)
target_compile_features(greenhouse_lora PUBLIC cxx_std_17)
target_include_directories(greenhouse_lora PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_definitions(greenhouse_lora PRIVATE GREENHOUSE_LORA_VERSION="${PROJECT_VERSION}")

include(CTest)
if(BUILD_TESTING)
    add_executable(core_tests tests/cpp/foundation.cpp)
    target_link_libraries(core_tests PRIVATE greenhouse_lora)
    foreach(header IN ITEMS clock status storage types version frames stream window routing reports transactions dispatch recovery samples sample_store time_sync ewm22m)
        set(unit "${CMAKE_CURRENT_BINARY_DIR}/check_${header}.cpp")
        file(GENERATE OUTPUT "${unit}" CONTENT "#include <greenhouse_lora/${header}.hpp>\n")
        target_sources(core_tests PRIVATE "${unit}")
    endforeach()
    foreach(suite IN ITEMS clock command storage)
        add_test(NAME core.${suite} COMMAND core_tests ${suite})
    endforeach()

    add_executable(frame_tests tests/cpp/frames.cpp)
    target_link_libraries(frame_tests PRIVATE greenhouse_lora)
    foreach(suite IN ITEMS fields stream window)
        add_test(NAME v1.${suite} COMMAND frame_tests ${suite})
    endforeach()
    find_package(Python3 3.10 REQUIRED COMPONENTS Interpreter)
    add_test(NAME v1.vectors COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/vectors.py" $<TARGET_FILE:frame_tests>)

    add_executable(routing_tests tests/cpp/routing.cpp)
    target_link_libraries(routing_tests PRIVATE greenhouse_lora)
    foreach(suite IN ITEMS ingress limits)
        add_test(NAME routing.${suite} COMMAND routing_tests ${suite})
    endforeach()
    add_test(NAME routing.reference COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/routing.py" $<TARGET_FILE:routing_tests>)

    add_executable(operation_tests tests/cpp/operations.cpp)
    target_link_libraries(operation_tests PRIVATE greenhouse_lora)
    foreach(suite IN ITEMS scheduling ledger exchange integration deadlines)
        add_test(NAME operations.${suite} COMMAND operation_tests ${suite})
    endforeach()
    add_test(NAME operations.replay COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/replay.py" $<TARGET_FILE:operation_tests>)

    add_executable(diff_reports tests/cpp/diff_reports.cpp)
    target_link_libraries(diff_reports PRIVATE greenhouse_lora)
    foreach(suite IN ITEMS interruption matrix)
        add_test(NAME differential.${suite} COMMAND Python3::Interpreter
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/diff_reports.py" $<TARGET_FILE:diff_reports> ${suite})
    endforeach()

    add_executable(diff_transactions tests/cpp/diff_transactions.cpp)
    target_link_libraries(diff_transactions PRIVATE greenhouse_lora)
    add_test(NAME differential.protocol COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/diff_protocol.py"
             $<TARGET_FILE:frame_tests> $<TARGET_FILE:diff_transactions>)

    add_executable(exit_integration tests/cpp/exit_integration.cpp)
    target_link_libraries(exit_integration PRIVATE greenhouse_lora)
    add_test(NAME exit.integration COMMAND exit_integration)
    add_test(NAME exit.budget COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/exit_budget.py" $<TARGET_FILE:mixed_replay>)
    add_test(NAME mixed.forwarding COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/exit_budget.py" $<TARGET_FILE:mixed_replay> --forwarding)
    add_test(NAME exit.audit COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/exit_audit.py")

    find_package(Threads REQUIRED)
    add_executable(mixed_replay tests/cpp/mixed.cpp)
    target_link_libraries(mixed_replay PRIVATE greenhouse_lora Threads::Threads)
    foreach(suite IN ITEMS edges matrix)
        add_test(NAME mixed.${suite} COMMAND Python3::Interpreter
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/mixed.py" $<TARGET_FILE:mixed_replay> ${suite})
    endforeach()

    add_executable(storage_probe tests/cpp/storage_probe.cpp)
    target_link_libraries(storage_probe PRIVATE greenhouse_lora)
    target_link_options(storage_probe PRIVATE -Wl,--wrap=write -Wl,--wrap=fsync)
    add_test(NAME storage.probe COMMAND storage_probe)
    add_test(NAME storage.replay COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/exit_budget.py" $<TARGET_FILE:mixed_replay> --storage)

    add_test(NAME wake.detection COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/wake.py" $<TARGET_FILE:mixed_replay>)

    add_test(NAME handover.cost COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/handover.py" $<TARGET_FILE:mixed_replay>)

    add_test(NAME scale.comparison COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/scale.py" $<TARGET_FILE:mixed_replay>)

    add_test(NAME evidence.reuse COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/reuse.py" $<TARGET_FILE:mixed_replay>)

    add_test(NAME roles.load COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/roles.py" $<TARGET_FILE:mixed_replay>)

    add_test(NAME probes.yield COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/probe_yield.py" $<TARGET_FILE:mixed_replay>)
    add_test(NAME receipts.window COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/receipt_window.py" $<TARGET_FILE:mixed_replay>)

    add_executable(qv12_replay tests/cpp/qv12_replay.cpp)
    target_link_libraries(qv12_replay PRIVATE greenhouse_lora)
    add_test(NAME qv12.baseline COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/qv12_baseline.py" $<TARGET_FILE:qv12_replay>)

    add_executable(continuity_tests tests/cpp/continuity.cpp)
    target_link_libraries(continuity_tests PRIVATE greenhouse_lora)
    add_test(NAME samples.continuity COMMAND continuity_tests)
    add_executable(receipt_tests tests/cpp/receipts.cpp)
    target_link_libraries(receipt_tests PRIVATE greenhouse_lora)
    add_test(NAME samples.receipts COMMAND receipt_tests)

    add_executable(sample_tests tests/cpp/samples.cpp)
    target_link_libraries(sample_tests PRIVATE greenhouse_lora)
    foreach(suite IN ITEMS vectors dictionary limits compatibility replay)
        add_test(NAME samples.${suite} COMMAND sample_tests ${suite}
                 "${CMAKE_CURRENT_SOURCE_DIR}/tests/vectors/design04.txt")
    endforeach()

    add_executable(recovery_tests tests/cpp/recovery.cpp)
    target_link_libraries(recovery_tests PRIVATE greenhouse_lora)
    foreach(suite IN ITEMS clock counters interruptions storage authenticated)
        add_test(NAME recovery.${suite} COMMAND recovery_tests ${suite})
    endforeach()

    add_executable(gateway_tests tests/cpp/gateway.cpp)
    target_link_libraries(gateway_tests PRIVATE greenhouse_lora)
    add_test(NAME design.gateway COMMAND gateway_tests)
    add_executable(revocation_tests tests/cpp/revocation.cpp)
    target_link_libraries(revocation_tests PRIVATE greenhouse_lora)
    add_test(NAME design.revocation COMMAND revocation_tests)
    add_executable(time_sync_tests tests/cpp/time_sync.cpp)
    target_link_libraries(time_sync_tests PRIVATE greenhouse_lora)
    add_test(NAME design.time_sync COMMAND time_sync_tests)

    add_executable(ewm22m_tests tests/cpp/ewm22m.cpp)
    target_link_libraries(ewm22m_tests PRIVATE greenhouse_lora)
    add_test(NAME m5.ewm22m COMMAND ewm22m_tests)

    add_executable(dispatch_tests tests/cpp/dispatch.cpp)
    target_link_libraries(dispatch_tests PRIVATE greenhouse_lora)
    foreach(suite IN ITEMS ownership authentication paths)
        add_test(NAME design.${suite} COMMAND dispatch_tests ${suite})
    endforeach()

    add_executable(design_review tests/cpp/design_review.cpp)
    target_link_libraries(design_review PRIVATE greenhouse_lora)
    add_test(NAME design.interfaces COMMAND design_review)
    add_test(NAME design.budgets COMMAND Python3::Interpreter
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/cpp/design_budgets.py")
endif()
