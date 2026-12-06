add_executable(test_layoutengine
    test_layoutengine.cpp
)

target_link_libraries(test_layoutengine
    PRIVATE
        noctalia_desktop_layout
)

add_test(NAME layout_engine COMMAND test_layoutengine)
