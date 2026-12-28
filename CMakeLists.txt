cmake_minimum_required(VERSION 3.16)
project(phoenix_proc CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

option(PHOENIX_BUILD_GUI "Build the Qt5 Widgets GUI (phoenix-gui)" ON)
option(PHOENIX_BUILD_TESTS "Build the self-test program" ON)

# ---- libusb (Linux, macOS, Windows) -------------------------------------
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(USB QUIET libusb-1.0)
endif()
if(NOT USB_FOUND)
  find_path(USB_INCLUDE_DIR libusb.h PATH_SUFFIXES libusb-1.0)
  find_library(USB_LIBRARY NAMES usb-1.0 libusb-1.0 usb)
  if(USB_INCLUDE_DIR AND USB_LIBRARY)
    set(USB_FOUND TRUE)
    set(USB_INCLUDE_DIRS ${USB_INCLUDE_DIR})
    set(USB_LIBRARIES ${USB_LIBRARY})
  endif()
endif()
if(NOT USB_FOUND)
  message(FATAL_ERROR "libusb-1.0 not found. Install libusb development files.")
endif()

find_package(Threads REQUIRED)

# ---- core library -------------------------------------------------------
add_library(phoenix_core STATIC
  src/util.cpp
  src/rc6.cpp
  src/image.cpp
  src/elf.cpp
  src/usb.cpp
  src/state.cpp
  src/private.cpp
  src/plugins.cpp
  src/modules.cpp
  src/flash.cpp
  src/bringup.cpp
)
target_include_directories(phoenix_core PUBLIC src ${USB_INCLUDE_DIRS})
target_include_directories(phoenix_core PRIVATE ${USB_INCLUDE_DIRS})
target_link_libraries(phoenix_core PUBLIC ${USB_LIBRARIES} Threads::Threads ${CMAKE_DL_LIBS})
if(WIN32)
  # libusb on Windows needs SetupAPI; the import library normally handles it.
elseif(APPLE)
  target_link_libraries(phoenix_core PUBLIC "-framework IOKit" "-framework CoreFoundation")
endif()

# ---- command line tool --------------------------------------------------
add_executable(phoenix-proc src/cli.cpp)
target_link_libraries(phoenix-proc PRIVATE phoenix_core)

# ---- GUI ----------------------------------------------------------------
if(PHOENIX_BUILD_GUI)
  find_package(Qt5 COMPONENTS Widgets QUIET)
  if(Qt5_FOUND)
    add_executable(phoenix-gui
      src/gui/main.cpp
      src/gui/mainwindow.cpp
      src/gui/icons.cpp
    )
    target_link_libraries(phoenix-gui PRIVATE Qt5::Widgets)
    if(APPLE)
      set_target_properties(phoenix-gui PROPERTIES MACOSX_BUNDLE FALSE)
    endif()
  else()
    message(WARNING "Qt5 Widgets not found: phoenix-gui will not be built")
  endif()
endif()

# ---- self test ----------------------------------------------------------
if(PHOENIX_BUILD_TESTS)
  add_executable(phoenix-selftest tests/selftest.cpp)
  target_link_libraries(phoenix-selftest PRIVATE phoenix_core)
endif()

install(TARGETS phoenix-proc RUNTIME DESTINATION bin)
if(TARGET phoenix-gui)
  install(TARGETS phoenix-gui RUNTIME DESTINATION bin)
endif()
