include(FetchContent)
FetchContent_Declare(unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG        v2.5.2
)
FetchContent_MakeAvailable(unity)

set(TEST_SUPPRESS -Wno-missing-prototypes)

# v0.1 — core
add_executable(test_space_packet unit/test_space_packet.c)
target_link_libraries(test_space_packet PRIVATE obsw unity)
target_compile_options(test_space_packet PRIVATE ${TEST_SUPPRESS})
add_test(NAME space_packet COMMAND test_space_packet)

add_executable(test_dispatcher unit/test_dispatcher.c)
target_link_libraries(test_dispatcher PRIVATE obsw unity)
target_compile_options(test_dispatcher PRIVATE ${TEST_SUPPRESS})
add_test(NAME dispatcher COMMAND test_dispatcher)

add_executable(test_tm_store unit/test_tm_store.c)
target_link_libraries(test_tm_store PRIVATE obsw unity)
target_compile_options(test_tm_store PRIVATE ${TEST_SUPPRESS})
add_test(NAME tm_store COMMAND test_tm_store)

# v0.2 — framing
add_executable(test_tc_frame unit/test_tc_frame.c)
target_link_libraries(test_tc_frame PRIVATE obsw unity)
target_compile_options(test_tc_frame PRIVATE ${TEST_SUPPRESS})
add_test(NAME tc_frame COMMAND test_tc_frame)

add_executable(test_tm_frame unit/test_tm_frame.c)
target_link_libraries(test_tm_frame PRIVATE obsw unity)
target_compile_options(test_tm_frame PRIVATE ${TEST_SUPPRESS})
add_test(NAME tm_frame COMMAND test_tm_frame)

# v0.3 — PUS-C services
add_executable(test_s1 unit/test_s1.c)
target_link_libraries(test_s1 PRIVATE obsw unity)
target_compile_options(test_s1 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s1 COMMAND test_s1)

add_executable(test_s3 unit/test_s3.c)
target_link_libraries(test_s3 PRIVATE obsw unity)
target_compile_options(test_s3 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s3 COMMAND test_s3)

add_executable(test_s5 unit/test_s5.c)
target_link_libraries(test_s5 PRIVATE obsw unity)
target_compile_options(test_s5 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s5 COMMAND test_s5)

add_executable(test_s17 unit/test_s17.c)
target_link_libraries(test_s17 PRIVATE obsw unity)
target_compile_options(test_s17 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s17 COMMAND test_s17)

add_executable(test_s9 unit/test_s9.c)
target_link_libraries(test_s9 PRIVATE obsw unity)
target_compile_options(test_s9 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s9 COMMAND test_s9)

add_executable(test_s11 unit/test_s11.c)
target_link_libraries(test_s11 PRIVATE obsw unity)
target_compile_options(test_s11 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s11 COMMAND test_s11)

add_executable(test_s12 unit/test_s12.c)
target_link_libraries(test_s12 PRIVATE obsw unity)
target_compile_options(test_s12 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s12 COMMAND test_s12)

add_executable(test_s19 unit/test_s19.c)
target_link_libraries(test_s19 PRIVATE obsw unity)
target_compile_options(test_s19 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s19 COMMAND test_s19)

add_executable(test_obt unit/test_obt.c)
target_link_libraries(test_obt PRIVATE obsw unity)
target_compile_options(test_obt PRIVATE ${TEST_SUPPRESS})
add_test(NAME obt COMMAND test_obt)

add_executable(test_dashboard unit/test_dashboard.c)
target_link_libraries(test_dashboard PRIVATE obsw unity)
target_compile_options(test_dashboard PRIVATE ${TEST_SUPPRESS})
add_test(NAME dashboard COMMAND test_dashboard)

# v0.4 — FDIR
add_executable(test_fsm unit/test_fsm.c)
target_link_libraries(test_fsm PRIVATE obsw unity)
target_compile_options(test_fsm PRIVATE ${TEST_SUPPRESS})
add_test(NAME fsm COMMAND test_fsm)

add_executable(test_watchdog unit/test_watchdog.c)
target_link_libraries(test_watchdog PRIVATE obsw unity)
target_compile_options(test_watchdog PRIVATE ${TEST_SUPPRESS})
add_test(NAME watchdog COMMAND test_watchdog)

add_executable(test_task_monitor unit/test_task_monitor.c)
target_link_libraries(test_task_monitor PRIVATE obsw unity)
target_compile_options(test_task_monitor PRIVATE ${TEST_SUPPRESS})
add_test(NAME task_monitor COMMAND test_task_monitor)

add_executable(test_standby_timer unit/test_standby_timer.c)
target_link_libraries(test_standby_timer PRIVATE obsw unity)
target_compile_options(test_standby_timer PRIVATE ${TEST_SUPPRESS})
add_test(NAME standby_timer COMMAND test_standby_timer)

add_executable(test_s5_fdir unit/test_s5_fdir.c)
target_link_libraries(test_s5_fdir PRIVATE obsw obsw_srdb_generated unity)
target_compile_options(test_s5_fdir PRIVATE ${TEST_SUPPRESS})
add_test(NAME s5_fdir COMMAND test_s5_fdir)

# v0.5 — AOCS (including bdot)

add_executable(test_bdot unit/test_bdot.c)
target_link_libraries(test_bdot PRIVATE obsw unity m)
target_compile_options(test_bdot PRIVATE ${TEST_SUPPRESS})
add_test(NAME bdot COMMAND test_bdot)

add_executable(test_adcs unit/test_adcs.c)
target_link_libraries(test_adcs PRIVATE obsw unity m)
target_compile_options(test_adcs PRIVATE ${TEST_SUPPRESS})
add_test(NAME adcs COMMAND test_adcs)

add_executable(test_pointing unit/test_pointing.c)
target_link_libraries(test_pointing PRIVATE obsw unity m)
target_compile_options(test_pointing PRIVATE ${TEST_SUPPRESS})
add_test(NAME pointing COMMAND test_pointing)

add_executable(test_thruster unit/test_thruster.c)
target_link_libraries(test_thruster PRIVATE obsw unity m)
target_compile_options(test_thruster PRIVATE ${TEST_SUPPRESS})
add_test(NAME thruster COMMAND test_thruster)

# Integration
add_executable(test_tc_pipeline integration/test_tc_pipeline.c)
target_link_libraries(test_tc_pipeline PRIVATE obsw unity)
target_compile_options(test_tc_pipeline PRIVATE ${TEST_SUPPRESS})
add_test(NAME tc_pipeline COMMAND test_tc_pipeline)

add_executable(test_s6 unit/test_s6.c)
target_link_libraries(test_s6 PRIVATE obsw unity)
target_compile_options(test_s6 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s6 COMMAND test_s6)

add_executable(test_s8 unit/test_s8.c)
target_link_libraries(test_s8 PRIVATE obsw unity)
target_compile_options(test_s8 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s8 COMMAND test_s8)

add_executable(test_s20 unit/test_s20.c)
target_link_libraries(test_s20 PRIVATE obsw unity)
target_compile_options(test_s20 PRIVATE ${TEST_SUPPRESS})
add_test(NAME s20 COMMAND test_s20)

if(OBSW_ENABLE_ORBITFABRIC_CONTRACT)
    add_executable(test_orbitfabric_contract_adapter
        unit/test_orbitfabric_contract_adapter.c
        ../sim/orbitfabric_contract_adapter.c
    )
    target_link_libraries(test_orbitfabric_contract_adapter PRIVATE unity)
    target_include_directories(test_orbitfabric_contract_adapter PRIVATE
        ${PROJECT_SOURCE_DIR}/sim
        ${ORBITFABRIC_CONTRACT_DIR}
    )
    target_compile_options(test_orbitfabric_contract_adapter PRIVATE ${TEST_SUPPRESS})
    add_test(NAME orbitfabric_contract_adapter
             COMMAND test_orbitfabric_contract_adapter)
endif()