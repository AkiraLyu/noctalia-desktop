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

add_executable(test_widget_volume
    test_widget_volume.cpp
)

target_link_libraries(test_widget_volume
    PRIVATE
        noctalia_desktop_widget_parser
        noctalia_desktop_volume_classifier
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test_widget_volume PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME widget_volume COMMAND test_widget_volume)

add_executable(test_stacks
    test_stacks.cpp
)

target_link_libraries(test_stacks
    PRIVATE
        noctalia_desktop_stack_engine
        noctalia_desktop_layout
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(test_stacks PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME stacks COMMAND test_stacks)
