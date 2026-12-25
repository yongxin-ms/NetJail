cmake_minimum_required(VERSION 3.20)
project(NetJail CXX RC)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_definitions(UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=0x0A000006)
if(MSVC)
  add_compile_options(/utf-8 /W4 /permissive-)
else()
  add_compile_options(-Wall -Wextra -municode)
  add_link_options(-municode -static)
endif()
set(LIBS ole32 oleaut32 uuid shell32 advapi32 user32 gdi32 comctl32 uxtheme)

file(GLOB SELF_TEMP_SRC_FILES
	"src/*.cpp"
	"src/*.rc"
	"src/*.h"
	)
source_group(src FILES ${SELF_TEMP_SRC_FILES})
list(APPEND SELF_SRC_FILES ${SELF_TEMP_SRC_FILES})

add_executable(NetJail WIN32 ${SELF_SRC_FILES})
target_link_libraries(NetJail PRIVATE ${LIBS})

# 测试：用假防火墙，不需要管理员，也不会改系统设置
add_executable(core_tests tests/core_tests.cpp src/core.cpp)
target_link_libraries(core_tests PRIVATE ${LIBS})
if(MSVC)
  target_link_options(NetJail PRIVATE /MANIFEST:NO)
endif()
