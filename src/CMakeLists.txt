add_library(obsw STATIC
    ccsds/space_packet.c
    ccsds/tc_frame.c
    ccsds/tm_frame.c
    tc/dispatcher.c
    tm/store.c
    pus/pus_tm.c
    pus/s1.c
    pus/s3.c
    pus/s5.c
    pus/s6.c
    pus/s8.c
    pus/s9.c
    pus/s11.c
    pus/s12.c
    pus/s19.c
    pus/s17.c
    pus/s20.c
    fdir/fsm.c
    fdir/watchdog.c
    fdir/task_monitor.c
    fdir/standby_timer.c
    aocs/bdot.c
    aocs/adcs.c
    aocs/pointing.c
    aocs/thruster.c
    time/obt.c
    ui/dashboard.c
)

target_include_directories(obsw PUBLIC
    ${PROJECT_SOURCE_DIR}/include
)

set_target_properties(obsw PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

target_link_libraries(obsw PUBLIC obsw_srdb_generated)