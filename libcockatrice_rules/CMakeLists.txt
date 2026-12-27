# Every .h and .cpp under libcockatrice/rules is part of the library: to add one, just add the file.
file(GLOB_RECURSE HEADERS CONFIGURE_DEPENDS libcockatrice/rules/*.h)
file(GLOB_RECURSE SOURCES CONFIGURE_DEPENDS libcockatrice/rules/*.cpp)

add_library(libcockatrice_rules STATIC ${HEADERS} ${SOURCES})

# The Commander Party catalog is data: one JSON file, embedded as a raw string at configure time so the
# server needs no data path of its own. Editing the JSON re-runs CMake and rebuilds the library.
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/libcockatrice/rules/commander_party.json" COMMANDER_PARTY_JSON)
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/libcockatrice/rules/commander_party_json.h.in"
               "${CMAKE_CURRENT_BINARY_DIR}/libcockatrice/rules/commander_party_json.h" @ONLY)

target_include_directories(libcockatrice_rules PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR})

target_link_libraries(libcockatrice_rules PUBLIC libcockatrice_utility ${QT_CORE_MODULE})
