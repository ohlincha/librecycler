cmake_minimum_required(VERSION 3.21)
project(LibreCycler VERSION 0.8.8 LANGUAGES CXX)

# LibreCycler: open software for battery cyclers.
# Layout:  src/core    cycler files, messages and analysis, thermometer (Qt Core)
#          src/cycler  the window            src/app  plot, theme, number fields, thermometer in the window
#          src/cli     librecycler-cli (drives the window), cyclecheck (analysis on the command line, for tests)
#          tests       QtTest

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Core)

add_compile_definitions(LIBRECYCLER_VERSION="${PROJECT_VERSION}")
if(MSVC)
  add_compile_options(/W4 /permissive- /utf-8)
  add_compile_definitions(NOMINMAX)
else()
  add_compile_options(-Wall -Wextra)
endif()

file(GLOB CORE_SOURCES CONFIGURE_DEPENDS src/core/*.cpp src/core/*.h)
add_library(cycler_core STATIC ${CORE_SOURCES})
target_include_directories(cycler_core PUBLIC src)
target_link_libraries(cycler_core PUBLIC Qt6::Core)
if(WIN32)
  target_link_libraries(cycler_core PUBLIC setupapi iphlpapi advapi32)
else()
  if(APPLE)   # the USB thermometer
    target_link_libraries(cycler_core PUBLIC "-framework IOKit" "-framework CoreFoundation")
  endif()
  # libpcap is loaded at run time (dlopen) for listening to the cycler; no build-time dependency
  target_link_libraries(cycler_core PUBLIC ${CMAKE_DL_LIBS})
endif()

add_executable(cyclecheck src/cli/cyclecheck.cpp)
target_link_libraries(cyclecheck PRIVATE cycler_core)

option(LIBRECYCLER_GUI "Build the graphical program" ON)
if(LIBRECYCLER_GUI)
  find_package(Qt6 REQUIRED COMPONENTS Widgets Network)
  file(GLOB CYCLER_SOURCES CONFIGURE_DEPENDS src/cycler/*.cpp src/cycler/*.h)
  qt_add_executable(librecycler WIN32 MACOSX_BUNDLE ${CYCLER_SOURCES} src/cli/summary.cpp src/cli/summary.h src/app/plot.cpp src/app/plot.h src/app/sispinbox.cpp src/app/sispinbox.h src/app/theme.cpp
                    src/app/theme.h src/app/thermo.cpp src/app/thermo.h src/app/format.cpp src/app/format.h)
  qt_add_resources(librecycler cyclericon PREFIX "/" BASE resources FILES resources/icon.png)
  set(CYCLER_THEME resources/theme.qss resources/chevron.png
      resources/fonts/Inter-Regular.ttf resources/fonts/Inter-Medium.ttf resources/fonts/Inter-SemiBold.ttf
      resources/fonts/Inter-Bold.ttf resources/fonts/JetBrainsMono-Regular.ttf resources/fonts/JetBrainsMono-SemiBold.ttf)
  qt_add_resources(librecycler cyclertheme PREFIX "/" BASE resources FILES ${CYCLER_THEME})
  file(GLOB CYCLER_HELP CONFIGURE_DEPENDS src/cycler/help/*.html)
  qt_add_resources(librecycler cyclerhelp PREFIX "/help" BASE src/cycler/help FILES ${CYCLER_HELP})
  target_link_libraries(librecycler PRIVATE cycler_core Qt6::Widgets Qt6::Network)
  add_executable(librecycler-cli src/cli/cyclerremote.cpp src/cli/summary.cpp src/cli/summary.h src/cycler/remoteclient.h)   # files without a window; drives the open one
  target_link_libraries(librecycler-cli PRIVATE cycler_core Qt6::Core Qt6::Network)
  target_include_directories(librecycler-cli PRIVATE src)
  set_target_properties(librecycler PROPERTIES OUTPUT_NAME LibreCycler)
  if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(librecycler PRIVATE -Wno-missing-field-initializers)
  endif()
endif()

include(cmake/Install.cmake)

enable_testing()
find_package(Qt6 REQUIRED COMPONENTS Test)
file(GLOB TEST_SOURCES CONFIGURE_DEPENDS tests/test_*.cpp)
foreach(src ${TEST_SOURCES})
  get_filename_component(name ${src} NAME_WE)
  add_executable(${name} ${src})
  target_link_libraries(${name} PRIVATE cycler_core Qt6::Test)
  target_compile_definitions(${name} PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
  if(name STREQUAL "test_clinumber")   # runs the command-line programs
    target_compile_definitions(${name} PRIVATE CYCLECHECK="$<TARGET_FILE:cyclecheck>")
    add_dependencies(${name} cyclecheck)
    if(TARGET librecycler-cli)
      target_compile_definitions(${name} PRIVATE CYCLER_CLI="$<TARGET_FILE:librecycler-cli>")
      add_dependencies(${name} librecycler-cli)
    endif()
  endif()
  add_test(NAME ${name} COMMAND ${name})
endforeach()
if(LIBRECYCLER_GUI)   # the windows themselves (without a screen)
  set(CYCLER_WINDOW ${CYCLER_SOURCES})
  list(FILTER CYCLER_WINDOW EXCLUDE REGEX "/main\\.cpp$")
  add_executable(test_cyclerwindow tests/gui/test_cyclerwindow.cpp ${CYCLER_WINDOW} src/app/plot.cpp src/app/plot.h
                 src/app/sispinbox.cpp src/app/sispinbox.h src/app/theme.cpp src/app/theme.h src/app/thermo.cpp src/app/thermo.h src/app/format.cpp src/app/format.h)
  target_link_libraries(test_cyclerwindow PRIVATE cycler_core Qt6::Widgets Qt6::Network Qt6::Test)
  qt_add_resources(test_cyclerwindow testcyclericon PREFIX "/" BASE resources FILES resources/icon.png)
  qt_add_resources(test_cyclerwindow testcyclertheme PREFIX "/" BASE resources FILES ${CYCLER_THEME})
  foreach(name test_cyclerwindow)
    target_compile_definitions(${name} PRIVATE TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests")
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
      target_compile_options(${name} PRIVATE -Wno-missing-field-initializers)
    endif()
    # one ctest entry for each test function: all in one took minutes
    foreach(part theStart simulatedCell themeInTheRunningWindow simulatedCycler cellNames nameStore namedFile excelExport temperatures
                 temperatureLogEnds fitsTheScreen scheduleNotKnown commandsOfTheOverview driven cyclesDialog comparisonShowsWholeRows
                 savedFirstCycleAsCommandLine)
      add_test(NAME ${name}_${part} COMMAND ${name} ${part})
      set_tests_properties(${name}_${part} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QTEST_FUNCTION_TIMEOUT=1200000")   # ms; every width of the window on a slow computer
    endforeach()
  endforeach()
endif()
