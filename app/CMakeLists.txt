cmake_minimum_required(VERSION 3.16)
# the version lives in one place: the VERSION file at the repository root
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../VERSION APP_VER LIMIT_COUNT 1)
if(NOT APP_VER)
  set(APP_VER "dev")
endif()
project(systemstatus LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG -ffunction-sections -fdata-sections")

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(systemstatus src/main.cpp src/sampler.h src/gpu.h src/history.h src/widgets.h)
target_compile_definitions(systemstatus PRIVATE APP_VERSION="${APP_VER}")
target_link_libraries(systemstatus PRIVATE Qt6::Widgets ${CMAKE_DL_LIBS})
target_link_options(systemstatus PRIVATE -Wl,--as-needed -Wl,--gc-sections)

install(TARGETS systemstatus RUNTIME DESTINATION bin)
