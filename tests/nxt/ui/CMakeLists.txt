add_executable(nxt_ui_tests
    main.cpp
    ui_types_test.cpp
)

target_link_libraries(nxt_ui_tests PRIVATE
    nxt_ui
    doctest::doctest
)

nxt_discover_tests_by_source(nxt_ui_tests
    PREFIX "ui"
    TIMEOUT 30
    LABELS default
    SOURCES
        ui_types_test.cpp
)
