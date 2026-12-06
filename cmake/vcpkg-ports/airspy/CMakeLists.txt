# Minimal build of libairspy (airspy.dll) for the vcpkg overlay port
# (portfile.cmake). Only the library, no airspy-tools.
#
# This file was generated with the help of an AI assistant (Claude Code).
#
# This program is free software; you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation; either version 2 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program; if not, write to the Free Software
# Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA

cmake_minimum_required(VERSION 3.16)
project(libairspy C)

find_package(PThreads4W REQUIRED)
find_path(LIBUSB_INCLUDE_DIR libusb.h PATH_SUFFIXES libusb-1.0 REQUIRED)
find_library(LIBUSB_LIBRARY NAMES libusb-1.0 usb-1.0 REQUIRED)

set(src ${CMAKE_CURRENT_SOURCE_DIR}/../libairspy/src)
add_library(airspy SHARED
    ${src}/airspy.c
    ${src}/iqconverter_float.c
    ${src}/iqconverter_int16.c)
target_include_directories(airspy PRIVATE ${src} ${LIBUSB_INCLUDE_DIR})
target_link_libraries(airspy PRIVATE ${LIBUSB_LIBRARY} PThreads4W::PThreads4W)
# The UCRT defines struct timespec, pthread.h must not do it again
target_compile_definitions(airspy PRIVATE HAVE_STRUCT_TIMESPEC _CRT_SECURE_NO_WARNINGS)

install(TARGETS airspy
    RUNTIME DESTINATION bin
    LIBRARY DESTINATION lib
    ARCHIVE DESTINATION lib)
install(FILES ${src}/airspy.h ${src}/airspy_commands.h DESTINATION include/libairspy)
