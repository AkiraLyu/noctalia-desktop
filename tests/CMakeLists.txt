add_executable(test_layoutengine
    test_layoutengine.cpp
)

target_link_libraries(test_layoutengine
    PRIVATE
        noctalia_desktop_layout
)

add_test(NAME layout_engine COMMAND test_layoutengine)

add_executable(test_theme
    test_theme.cpp
)

target_link_libraries(test_theme
    PRIVATE
        noctalia_desktop_theme_parser
)

add_test(NAME theme_parser COMMAND test_theme)
