cmake_minimum_required(VERSION 3.16)
project(cpustat-app LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_CXX_FLAGS_RELEASE "-O2 -DNDEBUG -ffunction-sections -fdata-sections")

find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_executable(cpustat-app src/main.cpp src/sampler.h src/history.h src/widgets.h)
target_link_libraries(cpustat-app PRIVATE Qt6::Widgets)
target_link_options(cpustat-app PRIVATE -Wl,--as-needed -Wl,--gc-sections)

install(TARGETS cpustat-app RUNTIME DESTINATION bin)
