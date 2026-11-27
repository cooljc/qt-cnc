# CMake toolchain for cross-compiling to Raspberry Pi OS inside the image
# built from packaging/rpi/Dockerfile. RPI_TRIPLET selects the target
# (aarch64-linux-gnu for 64-bit, arm-linux-gnueabihf for 32-bit).
if(NOT RPI_TRIPLET)
    set(RPI_TRIPLET "$ENV{RPI_TRIPLET}")
endif()
if(NOT RPI_TRIPLET)
    set(RPI_TRIPLET aarch64-linux-gnu)
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES RPI_TRIPLET)

set(CMAKE_SYSTEM_NAME Linux)
if(RPI_TRIPLET MATCHES "^aarch64")
    set(CMAKE_SYSTEM_PROCESSOR aarch64)
else()
    set(CMAKE_SYSTEM_PROCESSOR arm)
endif()

set(CMAKE_C_COMPILER   ${RPI_TRIPLET}-gcc)
set(CMAKE_CXX_COMPILER ${RPI_TRIPLET}-g++)
set(CMAKE_LIBRARY_ARCHITECTURE ${RPI_TRIPLET})

# Target libraries come from Debian's multiarch directories; host tools
# (moc, rcc, uic) from the build machine's Qt.
set(CMAKE_FIND_ROOT_PATH /)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_PREFIX_PATH /usr/lib/${RPI_TRIPLET}/cmake)
set(QT_HOST_PATH /usr)
set(QT_HOST_PATH_CMAKE_DIR /usr/lib/x86_64-linux-gnu/cmake)
set(ENV{PKG_CONFIG_LIBDIR} /usr/lib/${RPI_TRIPLET}/pkgconfig:/usr/share/pkgconfig)
