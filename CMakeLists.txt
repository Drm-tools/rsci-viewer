cmake_minimum_required(VERSION 3.19)
project(rsci-viewer VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.2 REQUIRED COMPONENTS Core Gui Widgets Network Charts)

# Protocol code: needs QtCore only, so it can be reused without the GUI.
add_library(rsci STATIC
  src/dcp/Crc.h src/dcp/Crc.cpp
  src/dcp/ReedSolomon.h src/dcp/ReedSolomon.cpp
  src/dcp/DcpDecoder.h src/dcp/DcpDecoder.cpp
  src/dcp/DcpEncoder.h src/dcp/DcpEncoder.cpp
  src/rsci/BitReader.h
  src/rsci/DrmChannels.h src/rsci/DrmChannels.cpp
  src/rsci/RsciControl.h src/rsci/RsciControl.cpp
  src/rsci/RsciDecoder.h src/rsci/RsciDecoder.cpp
  src/rsci/TagInfo.h src/rsci/TagInfo.cpp)
target_include_directories(rsci PUBLIC src)
target_link_libraries(rsci PUBLIC Qt6::Core)

add_executable(rsci-viewer
  src/main.cpp
  src/ui/UdpReceiver.h src/ui/UdpReceiver.cpp
  src/ui/PlotView.h src/ui/PlotView.cpp
  src/ui/StatusPanel.h src/ui/StatusPanel.cpp
  src/ui/MultiplexView.h src/ui/MultiplexView.cpp
  src/ui/ControlView.h src/ui/ControlView.cpp
  src/ui/MainWindow.h src/ui/MainWindow.cpp)
target_link_libraries(rsci-viewer PRIVATE rsci Qt6::Widgets Qt6::Network Qt6::Charts)
set_target_properties(rsci-viewer PROPERTIES WIN32_EXECUTABLE ON MACOSX_BUNDLE ON)

if(MSVC)
  target_compile_options(rsci PRIVATE /W4)
  target_compile_options(rsci-viewer PRIVATE /W4)
else()
  target_compile_options(rsci PRIVATE -Wall -Wextra)
  target_compile_options(rsci-viewer PRIVATE -Wall -Wextra)
endif()

include(GNUInstallDirs)
install(TARGETS rsci-viewer BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(UNIX AND NOT APPLE)
  install(FILES packaging/rsci-viewer.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  install(FILES packaging/rsci-viewer.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()

include(CTest)
if(BUILD_TESTING)
  find_package(Qt6 COMPONENTS Test)
  find_package(Python3 3.9 COMPONENTS Interpreter)
  if(Qt6Test_FOUND AND Python3_Interpreter_FOUND)
    # The simulator writes the packets that the tests decode. This runs when they are
    # missing, or when one of the two scripts has changed.
    set(test_data ${CMAKE_CURRENT_BINARY_DIR}/test-data)
    add_custom_command(OUTPUT ${test_data}/stamp
      COMMAND Python3::Interpreter ${CMAKE_CURRENT_SOURCE_DIR}/tests/make_fixtures.py ${test_data}
      COMMAND ${CMAKE_COMMAND} -E touch ${test_data}/stamp
      DEPENDS tests/make_fixtures.py tools/rsci_sim.py
      COMMENT "Generating test packets"
      VERBATIM)
    add_executable(tst_rsci tests/tst_rsci.cpp ${test_data}/stamp)
    target_compile_definitions(tst_rsci PRIVATE TEST_DATA_DIR="${test_data}")
    target_link_libraries(tst_rsci PRIVATE rsci Qt6::Test)
    add_test(NAME rsci COMMAND tst_rsci)
  else()
    message(STATUS "Tests are not built: they need Qt6 Test and Python 3.9")
  endif()
endif()
