# Whole-plugin tests: engine curves / timing / nulls, processor stress, state, sessions of released versions, Drum Multiview
# (with the installed ST Sat / ST EQ AUs loaded in-process) and editor snapshots (PNG).
#   StDcPluginTests [--state-compat] [--sound] [--listening] [--feel] [--auto-gain] [--snapshot <dir>] [--video <dir> [scene ...]]
# Links the plugin's shared-code library, so it exercises the real processor.
juce_add_console_app(StDcPluginTests PRODUCT_NAME "StDcPluginTests")
target_sources(StDcPluginTests PRIVATE PluginTests.cpp AutoGainTests.cpp FeelTests.cpp SoundTests.cpp PictureTests.cpp StateCompat.cpp VideoRender.cpp)
target_compile_features(StDcPluginTests PRIVATE cxx_std_20)
target_link_libraries(StDcPluginTests PRIVATE STDC)
target_include_directories(StDcPluginTests PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../Source")
target_include_directories(StDcPluginTests PRIVATE $<TARGET_PROPERTY:STDC,INCLUDE_DIRECTORIES>)
target_compile_definitions(StDcPluginTests PRIVATE $<TARGET_PROPERTY:STDC,COMPILE_DEFINITIONS> $<TARGET_PROPERTY:STDC,INTERFACE_COMPILE_DEFINITIONS>)

# sessions and references of the released versions (see fixtures/README.md), embedded so the tool runs anywhere
file(GLOB STDC_STATE_FIXTURES CONFIGURE_DEPENDS "${CMAKE_CURRENT_LIST_DIR}/fixtures/*.csv" "${CMAKE_CURRENT_LIST_DIR}/fixtures/*.gz" "${CMAKE_CURRENT_LIST_DIR}/fixtures/*.zip")
juce_add_binary_data(StDcStateFixtures HEADER_NAME "StateFixtures.h" NAMESPACE "StateFixtures" SOURCES ${STDC_STATE_FIXTURES})
target_link_libraries(StDcPluginTests PRIVATE StDcStateFixtures)

if(APPLE)
    target_link_libraries(StDcPluginTests PRIVATE "-framework AudioToolbox")
endif()
