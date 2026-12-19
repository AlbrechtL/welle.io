cmake_minimum_required(VERSION 3.16...4.0)

project(Welle.Io LANGUAGES C CXX)

file(READ "src/welle-gui/_current_version" VERSION_FILE)
string(STRIP ${VERSION_FILE} CURRENT_VERSION)
set(PROJECT_VERSION ${CURRENT_VERSION})

message ("Building project '${PROJECT_NAME}' version '${PROJECT_VERSION}'...")

if(NOT WELLE-IO_VERSION)
  set(WELLE-IO_VERSION ${PROJECT_VERSION})
endif()

set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 14)

option(BUILD_WELLE_IO    "Build Welle.io"                        ON  )
option(BUILD_WELLE_CLI   "Build welle-cli"                       ON  )
option(BUILD_WELLE_PI    "Build welle-pi"                        OFF )
option(LIBWELLE_STATIC   "Build the welle library as static"     ON  )
option(WITH_APP_BUNDLE   "Enable Application Bundle for macOS"   ON  )
option(KISS_FFT          "KISS FFT instead of FFTW"              OFF )
option(PROFILING         "Enable profiling (see docs/development/building.md)" OFF )
option(AIRSPY            "Compile with Airspy support"           ON )
option(RTLSDR            "Compile with RTL-SDR support"          ON )
option(SOAPYSDR          "Compile with SoapySDR support"         OFF )
option(V4L2_SDR          "Compile with Linux kernel SDR (V4L2) support" ON )
option(FLAC              "Compile with flac support for streaming" OFF )
option(FDK_AAC           "Use FDK-AAC instead of FAAD"           OFF )
option(BUILD_TESTS       "Build automated tests (CTest)"         OFF )

if(MSVC)
    # Windows build with Visual Studio (docs/development/building.md):
    # Standard C++ (also "and", "not" ...), UTF-8 sources, no warnings about
    # implicit conversions (like GCC's -Wall), M_PI & co., no deprecation
    # warnings for the POSIX names of the CRT (fdopen, strdup ...), no
    # min/max macros of windows.h
    set(CMAKE_C_STANDARD 11)
    add_compile_options("$<$<COMPILE_LANGUAGE:C,CXX>:/W3;/utf-8;/wd4244;/wd4267;/wd4305>"
        "$<$<COMPILE_LANGUAGE:CXX>:/permissive-;/Zc:__cplusplus>")
    # FFTW_DLL: import the data symbols of the FFTW DLL (fftwf_version)
    add_compile_definitions(_USE_MATH_DEFINES NOMINMAX FFTW_DLL
        _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS)
else()
    add_definitions(-Wall)
    add_definitions(-g)
endif()

if(MINGW)
    add_definitions(-municode)
endif()

if(NOT CMAKE_BUILD_TYPE)
   set(CMAKE_BUILD_TYPE "Release")
   message(STATUS "Build type not specified: defaulting to release.")
endif(NOT CMAKE_BUILD_TYPE)
set(CMAKE_BUILD_TYPE ${CMAKE_BUILD_TYPE} CACHE STRING "")

if(BUILD_TESTS)
    enable_testing()
endif()

list(INSERT CMAKE_MODULE_PATH 0 ${CMAKE_SOURCE_DIR}/cmake/Modules)

if(APPLE AND WITH_APP_BUNDLE)
    if(NOT DEFINED BUNDLE_INSTALL_DIR)
        set(BUNDLE_INSTALL_DIR "/Applications")
    endif()

    set(GUI_INSTALL_DIR "${BUNDLE_INSTALL_DIR}")
else()
    include(GNUInstallDirs)

    set(GUI_INSTALL_DIR "${CMAKE_INSTALL_BINDIR}")
endif()

if(BUILD_WELLE_IO)
    find_package(Qt6 COMPONENTS Widgets Quick QuickControls2 Multimedia Charts Qml Svg REQUIRED)
    find_package(Qt6 COMPONENTS LinguistTools REQUIRED) # translations (lupdate, lrelease)
    set(CMAKE_AUTOMOC ON)
    if(ANDROID AND Qt6Core_VERSION VERSION_LESS 6.8.0)
        # Woraround for QTBUG-106466
        set(CMAKE_AUTORCC ON)
    endif()
endif()

if(PROFILING)
    add_definitions(-DWITH_PROFILING)
endif()

find_package(ALSA)
if(ALSA_FOUND)
    add_definitions(-DHAVE_ALSA)
endif()


if(BUILD_WELLE_CLI AND NOT ANDROID)
    find_package(Lame REQUIRED)
    if (FLAC)
    find_package(FLACPP REQUIRED) # test if FLAC is installed on the system
    add_definitions(-DHAVE_FLAC)
    endif()
endif()

if (BUILD_WELLE_PI)
    find_package(ALSA REQUIRED)
    add_definitions(-DHAVE_ALSA)
endif()

find_package(Threads REQUIRED)

if(NOT ANDROID)
    if(KISS_FFT)
        add_definitions(-DKISSFFT)
        set(fft_sources src/libs/kiss_fft/kiss_fft.c)
        set(KISS_INCLUDE_DIRS src/libs/kiss_fft)
    else()
        find_package(FFTW3f REQUIRED)
        set(fft_sources "")
        set(KISS_INCLUDE_DIRS "")
    endif()
    if (FDK_AAC)
        find_package(FdkAac REQUIRED)
        if (FDKAAC_FOUND)
            add_definitions(-DDABLIN_AAC_FDKAAC)
            set(AAC_LIBRARIES ${FDKAAC_LIBRARIES})
            set(AAC_INCLUDE_DIRS ${FDKAAC_INCLUDE_DIRS})
        endif()
    else()
        find_package(Faad REQUIRED)
        if (FAAD_FOUND)
            add_definitions(-DDABLIN_AAC_FAAD2)
            set(AAC_LIBRARIES ${FAAD_LIBRARIES})
            set(AAC_INCLUDE_DIRS ${FAAD_INCLUDE_DIRS})
        endif()
    endif()
    find_package(MPG123 REQUIRED)
else()
    # For KISSFFT
    add_definitions(-DKISSFFT)
    include_directories(
        src/libs/kiss_fft
    )
    set(fft_sources
        src/libs/kiss_fft/kiss_fft.c
    )

    # For MPG123
    add_definitions(-DOPT_GENERIC)
    include_directories(
        src/libs/mpg123
    )
    set(mpg123_sources
        src/libs/mpg123/compat.c
        src/libs/mpg123/compat_str.c
        src/libs/mpg123/parse.c
        src/libs/mpg123/frame.c
        src/libs/mpg123/format.c
        src/libs/mpg123/dct64.c
        src/libs/mpg123/equalizer.c
        src/libs/mpg123/id3.c
        src/libs/mpg123/icy.c
        src/libs/mpg123/icy2utf8.c
        src/libs/mpg123/optimize.c
        src/libs/mpg123/readers.c
        src/libs/mpg123/tabinit.c
        src/libs/mpg123/libmpg123.c
        src/libs/mpg123/index.c
        src/libs/mpg123/layer1.c
        src/libs/mpg123/layer2.c
        src/libs/mpg123/layer3.c
        src/libs/mpg123/dither.c
        src/libs/mpg123/feature.c
        src/libs/mpg123/synth.c
        src/libs/mpg123/synth_real.c
        src/libs/mpg123/ntom.c
        src/libs/mpg123/synth_8bit.c
        src/libs/mpg123/synth_s32.c
        src/libs/mpg123/stringbuf.c
    )

    # For FAAD
    add_definitions(-DDABLIN_AAC_FAAD2)
    add_definitions(-DHAVE_CONFIG_H)
    include_directories(
        src/libs/faad2
        src/libs/faad2/include
        src/libs/faad2/libfaad
        src/libs/faad2/libfaad/codebook
    )
    set(faad_sources
        src/libs/faad2/libfaad/bits.c
        src/libs/faad2/libfaad/cfft.c
        src/libs/faad2/libfaad/common.c
        src/libs/faad2/libfaad/decoder.c
        src/libs/faad2/libfaad/drc.c
        src/libs/faad2/libfaad/drm_dec.c
        src/libs/faad2/libfaad/error.c
        src/libs/faad2/libfaad/filtbank.c
        src/libs/faad2/libfaad/hcr.c
        src/libs/faad2/libfaad/huffman.c
        src/libs/faad2/libfaad/ic_predict.c
        src/libs/faad2/libfaad/is.c
        src/libs/faad2/libfaad/lt_predict.c
        src/libs/faad2/libfaad/mdct.c
        src/libs/faad2/libfaad/mp4.c
        src/libs/faad2/libfaad/ms.c
        src/libs/faad2/libfaad/output.c
        src/libs/faad2/libfaad/pns.c
        src/libs/faad2/libfaad/ps_dec.c
        src/libs/faad2/libfaad/ps_syntax.c
        src/libs/faad2/libfaad/pulse.c
        src/libs/faad2/libfaad/rvlc.c
        src/libs/faad2/libfaad/sbr_dct.c
        src/libs/faad2/libfaad/sbr_dec.c
        src/libs/faad2/libfaad/sbr_e_nf.c
        src/libs/faad2/libfaad/sbr_fbt.c
        src/libs/faad2/libfaad/sbr_hfadj.c
        src/libs/faad2/libfaad/sbr_hfgen.c
        src/libs/faad2/libfaad/sbr_huff.c
        src/libs/faad2/libfaad/sbr_qmf.c
        src/libs/faad2/libfaad/sbr_syntax.c
        src/libs/faad2/libfaad/sbr_tf_grid.c
        src/libs/faad2/libfaad/specrec.c
        src/libs/faad2/libfaad/ssr.c
        src/libs/faad2/libfaad/ssr_fb.c
        src/libs/faad2/libfaad/ssr_ipqf.c
        src/libs/faad2/libfaad/syntax.c
        src/libs/faad2/libfaad/tns.c
    )
endif()

if (RTLSDR)
    find_package(LibRTLSDR REQUIRED)
endif()

if (AIRSPY)
    find_package(LibAIRSPY REQUIRED)
endif()

if (SOAPYSDR)
  find_package(SoapySDR NO_MODULE REQUIRED)
  # Note: SoapySDRConfig.cmake sets C++11 standard so it needs to be reset to C++14
  set(CMAKE_CXX_STANDARD 14)
endif()

include_directories(
    ${CMAKE_CURRENT_BINARY_DIR}
    src
    src/backend
    src/output
    src/various
    src/input
    src/gui
    src/libs/fec
    ${FFTW3F_INCLUDE_DIRS}
    ${KISS_INCLUDE_DIRS}
    ${AAC_INCLUDE_DIRS}
    ${LIBRTLSDR_INCLUDE_DIRS}
    ${LIBAIRSPY_INCLUDE_DIR}
    ${MPG123_INCLUDE_DIR}
    ${SoapySDR_INCLUDE_DIRS}
    ${FLACPP_INCLUDE_DIRS}
)

set(backend_sources
    src/backend/ensemble_wait.cpp
    src/backend/dab-audio.cpp
    src/backend/decoder_adapter.cpp
    src/backend/dab_decoder.cpp
    src/backend/mp2_scf_crc.cpp
    src/backend/dabplus_decoder.cpp
    src/backend/charsets.cpp
    src/backend/dab-constants.cpp
    src/backend/mot_manager.cpp
    src/backend/mot-carousel.cpp
    src/backend/packet-decoder.cpp
    src/backend/pad_decoder.cpp
    src/backend/spi-decoder.cpp
    src/backend/eep-protection.cpp
    src/backend/fib-processor.cpp
    src/backend/fic-handler.cpp
    src/backend/msc-handler.cpp
    src/backend/freq-interleaver.cpp
    src/backend/ofdm-decoder.cpp
    src/backend/ofdm-processor.cpp
    src/backend/coarse-frequency.cpp
    src/backend/frequency-shifter.cpp
    src/backend/phasereference.cpp
    src/backend/phasetable.cpp
    src/backend/tii-decoder.cpp
    src/backend/protTables.cpp
    src/backend/radio-receiver.cpp
    src/backend/tools.cpp
    src/backend/uep-protection.cpp
    src/backend/viterbi.cpp
    src/various/Socket.cpp
    src/various/channels.cpp
    src/various/library_versions.cpp
    src/various/fft.cpp
    src/various/profiling.cpp
    src/various/wavfile.c
    src/libs/fec/decode_rs_char.c
    src/libs/fec/encode_rs_char.c
    src/libs/fec/init_rs_char.c
)

set(welle_io_sources
    src/welle-gui/main.cpp
    src/welle-gui/app_setup.cpp
    src/welle-gui/audio_output.cpp
    src/welle-gui/mot_image_provider.cpp
    src/welle-gui/station_logos.cpp
    src/welle-gui/gui_helper.cpp
    src/welle-gui/radio_controller.cpp
    src/welle-gui/debug_output.cpp
    src/welle-gui/smoke_test.cpp
    src/welle-gui/waterfallitem.cpp
)

if(BUILD_WELLE_IO AND NOT ANDROID)
    # MPRIS. On Linux Qt6Gui already finds Qt6DBus, on Windows not.
    find_package(Qt6 COMPONENTS DBus)
endif()
if(Qt6DBus_FOUND)
    list(APPEND welle_io_sources
        src/welle-gui/mpris/mpris.cpp
        src/welle-gui/mpris/mpris_mp2.cpp
        src/welle-gui/mpris/mpris_mp2_player.cpp
    )
endif()

if(ANDROID)
    include_directories(
        src/welle-gui
    )
    list(APPEND welle_io_sources
        src/welle-gui/android_rtl_sdr.cpp
    )
endif()

set(welle_cli_sources
    src/welle-cli/welle-cli.cpp
    src/welle-cli/alsa-output.cpp
    src/welle-cli/webradiointerface.cpp
    src/welle-cli/jsonconvert.cpp
    src/welle-cli/webprogrammehandler.cpp
    src/welle-cli/tests.cpp
)

set(welle_pi_sources
    src/welle-pi/welle-pi.cpp
    src/welle-pi/options.cpp
    src/welle-pi/config_manager.cpp
    src/welle-pi/input_queue.cpp
    src/welle-pi/input_stdin.cpp
    src/welle-pi/input_sources.cpp
    src/welle-pi/screens.cpp
    src/welle-pi/ui_manager.cpp
    src/welle-pi/tty_display.cpp
    src/welle-pi/plugin_loader.cpp
    src/welle-pi/plugin_display.cpp
    src/welle-pi/volume.cpp
    src/welle-cli/alsa-output.cpp
)

set(input_sources
    src/input/input_factory.cpp
    src/input/null_device.cpp
    src/input/raw_file.cpp
    src/input/rtl_tcp.cpp
    src/input/software_agc.cpp
    src/input/rational_resampler.cpp
)

if(LIBRTLSDR_FOUND)
    add_definitions (-DHAVE_RTLSDR)
    set(input_sources  ${input_sources} src/input/rtl_sdr.cpp)
endif()

if(LIBAIRSPY_FOUND)
    add_definitions (-DHAVE_AIRSPY)
    set(input_sources  ${input_sources} src/input/airspy_sdr.cpp)
endif()

# Linux kernel SDR interface: only needs the kernel headers
if(V4L2_SDR AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANDROID)
    include(CheckIncludeFile)
    check_include_file(linux/videodev2.h HAVE_LINUX_VIDEODEV2_H)
    if(HAVE_LINUX_VIDEODEV2_H)
        add_definitions (-DHAVE_V4L2_SDR)
        set(HAVE_V4L2_SDR ON)
        set(input_sources ${input_sources} src/input/v4l2_sdr.cpp)
    endif()
endif()

if(SoapySDR_FOUND)
    add_definitions (-DHAVE_SOAPYSDR)
    set(input_sources  ${input_sources} src/input/soapy_sdr.cpp)
endif()

if(NOT GIT_COMMIT_HASH)
  execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_COMMIT_HASH
    OUTPUT_STRIP_TRAILING_WHITESPACE
  )
endif()

if(GIT_COMMIT_HASH)
  add_definitions("-DGITHASH=\"${GIT_COMMIT_HASH}\"")
endif()

if(NOT GIT_DESCRIBE)
  execute_process(
    COMMAND git describe --tags --long
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE GIT_DESCRIBE
    OUTPUT_STRIP_TRAILING_WHITESPACE
  )
endif()

if(GIT_DESCRIBE)
  add_definitions("-DGITDESCRIBE=\"${GIT_DESCRIBE}\"")
endif()

add_definitions("-DCURRENT_VERSION=\"${CURRENT_VERSION}\"")

STRING(TIMESTAMP BUILD_DATE "%s" UTC)
add_definitions("-DBUILD_DATE=\"${BUILD_DATE}\"")

if (LIBWELLE_STATIC)
  set(STATIC_OR_SHARED STATIC)
else ()
  set(STATIC_OR_SHARED SHARED)
endif()

add_library(welle ${STATIC_OR_SHARED}
    ${backend_sources}
    ${faad_sources}
    ${fft_sources}
    ${input_sources}
    ${mpg123_sources}
)

string(REGEX MATCHALL
    "([0-9]+)"
    LIB_MATCH
    "${CURRENT_VERSION}"
)

list(POP_FRONT LIB_MATCH LIB_MATCH_1)
list(POP_FRONT LIB_MATCH LIB_MATCH_2)
if (NOT LIB_MATCH STREQUAL "")
    list(POP_FRONT LIB_MATCH LIB_MATCH_3)
else ()
    set(LIB_MATCH_3 0)
endif ()

set_property(TARGET welle PROPERTY VERSION "${LIB_MATCH_1}.${LIB_MATCH_2}.${LIB_MATCH_3}")
set_property(TARGET welle PROPERTY SOVERSION "${LIB_MATCH_1}")
set_property(TARGET welle PROPERTY POSITION_INDEPENDENT_CODE ON)

target_link_libraries(welle PRIVATE
      ${LIBRTLSDR_LIBRARIES}
      ${LIBAIRSPY_LIBRARIES}
      ${FFTW3F_LIBRARIES}
      ${AAC_LIBRARIES}
      ${SoapySDR_LIBRARIES}
      ${MPG123_LIBRARIES}
)
if(WIN32)
    target_link_libraries(welle PRIVATE ws2_32) # Winsock (rtl_tcp)
endif()

if (NOT LIBWELLE_STATIC)
install(TARGETS welle
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
)
endif()

if(BUILD_WELLE_IO)
    set(executableName welle-io)

    if(CMAKE_AUTORCC)
        qt_add_executable (${executableName} MANUAL_FINALIZATION ${welle_io_sources} ${EXTRA_MOCS} src/welle-gui/resources.qrc)
    else()
        qt_add_resources(welle_io_sources src/welle-gui/resources.qrc)
        qt_add_executable (${executableName} MANUAL_FINALIZATION ${welle_io_sources} ${EXTRA_MOCS})
    endif()

    # Translations. "cmake --build build --target update_translations" runs
    # lupdate and updates the .ts files, the build compiles them to .qm files
    # (lrelease) and embeds them as :/i18n/<language>.qm. lupdate scans a
    # fixed list of files, the same on every platform: with the sources of
    # the targets, texts of files that are only built on some platforms
    # (Android, V4L2, MPRIS) would become obsolete.
    set(welle_io_ts_files
        src/welle-gui/i18n/de_DE.ts
        src/welle-gui/i18n/it_IT.ts
        src/welle-gui/i18n/hu_HU.ts
        src/welle-gui/i18n/nb_NO.ts
        src/welle-gui/i18n/fr_FR.ts
        src/welle-gui/i18n/pl_PL.ts
        src/welle-gui/i18n/ru_RU.ts
        src/welle-gui/i18n/nl_NL.ts
        src/welle-gui/i18n/es_ES.ts
        src/welle-gui/i18n/tr_TR.ts
    )
    file(GLOB_RECURSE welle_io_translation_sources CONFIGURE_DEPENDS
        src/welle-gui/*.cpp src/welle-gui/*.h src/welle-gui/*.qml
        src/input/*.cpp src/backend/*.cpp
    )
    qt_add_lupdate(
        TS_FILES ${welle_io_ts_files}
        SOURCES ${welle_io_translation_sources}
        LUPDATE_TARGET update_translations
        NO_GLOBAL_TARGET
    )
    # OUTPUT_LOCATION instead of QM_OUTPUT_DIRECTORY, which Qt 6.8 lacks
    set(welle_io_qm_dir ${CMAKE_CURRENT_BINARY_DIR}/i18n)
    set_source_files_properties(${welle_io_ts_files}
        PROPERTIES OUTPUT_LOCATION ${welle_io_qm_dir})
    qt_add_lrelease(
        TS_FILES ${welle_io_ts_files}
        QM_FILES_OUTPUT_VARIABLE welle_io_qm_files
        LRELEASE_TARGET release_translations
        NO_GLOBAL_TARGET
    )

    # Embeds the .qm files into a target (welle-io, the GUI tests)
    function(welle_add_translations target)
        qt_add_resources(${target} "welle_translations"
            PREFIX "/i18n"
            BASE ${welle_io_qm_dir}
            FILES ${welle_io_qm_files})
        add_dependencies(${target} release_translations)
    endfunction()
    welle_add_translations(${executableName})

    if(ANDROID)
        # Compute version code from CURRENT_VERSION value
        string(REGEX MATCH
          "^([0-9]+)\.([0-9]+)\.?([0-9]*)([^0-9]*)"
          CVC_MATCH
          "${CURRENT_VERSION}"
          )

        if(NOT CMAKE_MATCH_3 STREQUAL "")
          math(EXPR CURRENT_VERSION_CODE "${CMAKE_MATCH_1} * 100 + ${CMAKE_MATCH_2} * 10 + ${CMAKE_MATCH_3}")
        else()
          math(EXPR CURRENT_VERSION_CODE "${CMAKE_MATCH_1} * 100 + ${CMAKE_MATCH_2} * 10")
        endif()

        if(NOT CMAKE_MATCH_4 STREQUAL "")
          math(EXPR CURRENT_VERSION_CODE "${CURRENT_VERSION_CODE} - 1")
        endif()

        message (VERBOSE "CURRENT_VERSION_CODE: '${CURRENT_VERSION_CODE}'")

        if(CMAKE_AUTORCC)
            set_property(TARGET ${executableName} PROPERTY AUTORCC_OPTIONS "--no-zstd")
        endif()

        set_property(TARGET ${executableName} PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src/welle-gui/android)
        set_property(TARGET ${executableName} PROPERTY QT_ANDROID_VERSION_NAME ${CURRENT_VERSION})
        set_property(TARGET ${executableName} PROPERTY QT_ANDROID_VERSION_CODE ${CURRENT_VERSION_CODE})

        # Additional requirements when using Android
        target_link_libraries (${executableName} PRIVATE
            Qt6::CorePrivate
        )

        # Additional components to link to, because otherwise, the builder reports errors like this one:
        #   Skipping /usr/lib/qt-android-6.3-armeabi-v7a/plugins/platforminputcontexts/libplugins_platforminputcontexts_qtvirtualkeyboardplugin_armeabi-v7a.so. It has unmet dependencies: lib/libQt6VirtualKeyboard_armeabi-v7a.so.
        find_package(Qt6 COMPONENTS Svg REQUIRED)
        target_link_libraries (${executableName} PRIVATE
            Qt6::Svg
        )
        find_package(Qt6 COMPONENTS VirtualKeyboard)
        if(Qt6VirtualKeyboard_FOUND)
            target_link_libraries (${executableName} PRIVATE
                Qt6::VirtualKeyboard
            )
        endif()
        if(Qt6Core_VERSION_MAJOR EQUAL 6 AND Qt6Core_VERSION_MINOR GREATER_EQUAL 3)
            find_package(Qt6 COMPONENTS Quick3DUtils REQUIRED)
            target_link_libraries (${executableName} PRIVATE
                Qt6::Quick3DUtils
            )
        endif()
    else()
        # Qt6::DBus should not be used for Android
        find_package(Qt6 COMPONENTS DBus REQUIRED)
        target_link_libraries (${executableName} PRIVATE Qt6::DBus)
    endif()

    target_link_libraries (${executableName} PRIVATE
      welle
      Threads::Threads
      Qt6::Core Qt6::Widgets Qt6::Multimedia Qt6::Charts Qt6::Qml Qt6::Quick Qt6::QuickControls2
      Qt6::Svg # SVG icons, makes the deployment tools ship the SVG plugins
    )

    if(APPLE AND WITH_APP_BUNDLE)
        set(macOsIcon ${CMAKE_CURRENT_SOURCE_DIR}/src/welle-gui/icons/icon.icns)
        set_source_files_properties(${macOsIcon} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
        target_sources(${executableName} PRIVATE ${macOsIcon})

        set(SHORT_VERSION "${WELLE-IO_VERSION}")
        set(EXECUTABLE "${executableName}")
        set(TYPEINFO "io.welle.welle")
        set(PRODUCT_BUNDLE_IDENTIFIER "io.welle.welle")

        set_target_properties("${executableName}" PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/welle-io.plist
        )

        INSTALL (TARGETS ${executableName} BUNDLE DESTINATION ${GUI_INSTALL_DIR})
    elseif(WIN32)
        # Icon and version of welle-io.exe, no console window
        target_sources(${executableName} PRIVATE src/welle-gui/welle-io.rc)
        set_target_properties(${executableName} PROPERTIES WIN32_EXECUTABLE TRUE)
        # Qt writes PROJECT_VERSION into the manifest of welle-io.exe
        # (qt_finalize_target). It must be numeric: with "3.0-dev" Windows
        # refuses to start the program ("side-by-side configuration is
        # incorrect").
        string(REGEX MATCH "^[0-9]+(\\.[0-9]+)*" PROJECT_VERSION "${CURRENT_VERSION}")

        # "cmake --install" creates the folder of the Windows installer
        # (windows_installer.iss): welle-io.exe, the DLLs of vcpkg
        # (X_VCPKG_APPLOCAL_DEPS_INSTALL, CMakePresets.json), Qt (windeployqt)
        # and the Visual C++ runtime. The runtime DLLs are copied next to
        # welle-io.exe, so no redistributable has to be installed.
        if(TARGET Qt6::windeployqt)
            set(WINDEPLOYQT_EXECUTABLE "$<TARGET_FILE:Qt6::windeployqt>")
        else()
            find_program(WINDEPLOYQT_EXECUTABLE windeployqt
                HINTS "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_BINS}" REQUIRED)
        endif()
        INSTALL (TARGETS ${executableName} RUNTIME DESTINATION .)
        INSTALL (CODE "execute_process(COMMAND \"${WINDEPLOYQT_EXECUTABLE}\"
            --qmldir \"${CMAKE_CURRENT_SOURCE_DIR}/src/welle-gui/QML\"
            --no-translations --no-compiler-runtime
            \"\${CMAKE_INSTALL_PREFIX}/$<TARGET_FILE_NAME:${executableName}>\"
            COMMAND_ERROR_IS_FATAL ANY)")
        if(MSVC)
            set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
            set(CMAKE_INSTALL_UCRT_LIBRARIES OFF) # part of Windows 10 and 11
            set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
            include(InstallRequiredSystemLibraries)
            # vcruntime140_1.dll exists only for x64, CMake also adds the
            # x64 file to an ARM64 build
            if(NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
                list(FILTER CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS EXCLUDE REGEX "vcruntime[0-9]+_1\\.dll$")
            endif()
            INSTALL (PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION .)
        endif()
    elseif(NOT ANDROID AND NOT WIN32)
        INSTALL (TARGETS ${executableName} RUNTIME DESTINATION ${GUI_INSTALL_DIR})
        INSTALL (FILES src/welle-gui/doc/man/welle-io.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1/)

        if(UNIX AND NOT APPLE)
            INSTALL (FILES ${PROJECT_SOURCE_DIR}/io.welle.welle-gui.desktop DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications)
            INSTALL (FILES ${PROJECT_SOURCE_DIR}/io.welle.welle-gui.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/metainfo)

            INSTALL (FILES ${PROJECT_SOURCE_DIR}/src/welle-gui/icons/16x16/welle-io.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/16x16/apps RENAME io.welle.welle-gui.png)
            INSTALL (FILES ${PROJECT_SOURCE_DIR}/src/welle-gui/icons/24x24/welle-io.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/24x24/apps RENAME io.welle.welle-gui.png)
            INSTALL (FILES ${PROJECT_SOURCE_DIR}/src/welle-gui/icons/32x32/welle-io.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/32x32/apps RENAME io.welle.welle-gui.png)
            INSTALL (FILES ${PROJECT_SOURCE_DIR}/src/welle-gui/icons/48x48/welle-io.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/48x48/apps RENAME io.welle.welle-gui.png)
            INSTALL (FILES ${PROJECT_SOURCE_DIR}/src/welle-gui/icons/128x128/welle-io.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/128x128/apps RENAME io.welle.welle-gui.png)
            INSTALL (FILES ${PROJECT_SOURCE_DIR}/src/welle-gui/icons/256x256/welle-io.png DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/256x256/apps RENAME io.welle.welle-gui.png)
        endif()
    endif()
endif()

if(BUILD_WELLE_CLI AND NOT ANDROID)
    set(cliExecutableName welle-cli)
    add_executable (${cliExecutableName}
        ${welle_cli_sources}
        index.html.h
        index.js.h
        favicon.ico.h)

    if(CMAKE_BUILD_TYPE MATCHES Debug)
      SET_TARGET_PROPERTIES(${cliExecutableName} PROPERTIES COMPILE_FLAGS "-O2 -fno-omit-frame-pointer -fsanitize=address")
      SET_TARGET_PROPERTIES(${cliExecutableName} PROPERTIES LINK_FLAGS "-fno-omit-frame-pointer -fsanitize=address")
      if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        # GCC reports false -Wmaybe-uninitialized warnings inside <regex> with -O2 and ASan
        target_compile_options(${cliExecutableName} PRIVATE -Wno-maybe-uninitialized)
      endif()
    endif(CMAKE_BUILD_TYPE MATCHES Debug)

    target_link_libraries (${cliExecutableName}
      welle
      ${ALSA_LIBRARIES}
      ${LAME_LIBRARIES}
      ${FLACPP_LIBRARIES}
      Threads::Threads
    )

    find_program(RESOURCE_COMPILER xxd)
    add_custom_command(
        OUTPUT index.html.h
        COMMAND ${RESOURCE_COMPILER} -i -n index_html
                ${CMAKE_SOURCE_DIR}/src/welle-cli/index.html
                index.html.h
        DEPENDS ${CMAKE_SOURCE_DIR}/src/welle-cli/index.html)
    set_property(SOURCE index.html.h PROPERTY SKIP_AUTOMOC ON)

    add_custom_command(
        OUTPUT index.js.h
        COMMAND ${RESOURCE_COMPILER} -i -n index_js
                ${CMAKE_SOURCE_DIR}/src/welle-cli/index.js
                index.js.h
        DEPENDS ${CMAKE_SOURCE_DIR}/src/welle-cli/index.js)
    set_property(SOURCE index.js.h PROPERTY SKIP_AUTOMOC ON)

    add_custom_command(
        OUTPUT favicon.ico.h
        COMMAND ${RESOURCE_COMPILER} -i -n favicon_ico
                ${CMAKE_SOURCE_DIR}/src/welle-cli/favicon.ico
                favicon.ico.h
        DEPENDS ${CMAKE_SOURCE_DIR}/src/welle-cli/favicon.ico)
    set_property(SOURCE favicon.ico.h PROPERTY SKIP_AUTOMOC ON)

    if(UNIX AND NOT APPLE OR NOT WITH_APP_BUNDLE)
        INSTALL (TARGETS ${cliExecutableName} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        INSTALL (FILES src/welle-cli/doc/man/welle-cli.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1/)
    endif()
endif()

if (BUILD_WELLE_PI)
    set(piExecutableName welle-pi)
    add_executable (${piExecutableName} ${welle_pi_sources})
    if(CMAKE_BUILD_TYPE MATCHES Debug)
      SET_TARGET_PROPERTIES(${piExecutableName} PROPERTIES COMPILE_FLAGS "-O2 -fno-omit-frame-pointer -fsanitize=address")
      SET_TARGET_PROPERTIES(${piExecutableName} PROPERTIES LINK_FLAGS "-fno-omit-frame-pointer -fsanitize=address")
    endif(CMAKE_BUILD_TYPE MATCHES Debug)

    target_link_libraries (${piExecutableName}
        welle
        ${ALSA_LIBRARIES}
        ${CMAKE_DL_LIBS}
        Threads::Threads
    )

    # Plugins: welle-pi-<name>.so, found first in welle-pi-plugins/ next
    # to the executable (runs from the build tree), then here
    set(WELLE_PI_PLUGIN_DIR "${CMAKE_INSTALL_FULL_LIBDIR}/welle-pi")
    set(WELLE_PI_PLUGIN_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/welle-pi-plugins")
    set_source_files_properties(src/welle-pi/plugin_loader.cpp PROPERTIES
        COMPILE_DEFINITIONS WELLE_PI_PLUGIN_DIR="${WELLE_PI_PLUGIN_DIR}")
    add_subdirectory(src/welle-pi/plugins)

    if(BUILD_TESTS)
        add_executable(navigation_tests
            src/tests/navigation_tests.cpp
            src/welle-pi/ui_manager.cpp
        )
        target_include_directories(navigation_tests PRIVATE
            src/welle-pi
        )
        # checks are assert(); keep them in Release
        target_compile_options(navigation_tests PRIVATE -UNDEBUG)
        target_link_libraries(navigation_tests
            Threads::Threads
        )
        add_test(NAME unit.navigation COMMAND navigation_tests)
        set_tests_properties(unit.navigation PROPERTIES LABELS unit)

        add_executable(display_tests
            src/tests/display_tests.cpp
            src/welle-pi/screens.cpp
            src/welle-pi/tty_display.cpp
            src/welle-pi/ui_manager.cpp
        )
        target_include_directories(display_tests PRIVATE src/welle-pi)
        target_compile_options(display_tests PRIVATE -UNDEBUG)
        target_link_libraries(display_tests Threads::Threads)
        add_test(NAME unit.display COMMAND display_tests)
        set_tests_properties(unit.display PROPERTIES LABELS unit)

        add_executable(input_plugin_tests
            src/tests/input_plugin_tests.cpp
            src/welle-pi/input_sources.cpp
            src/welle-pi/input_stdin.cpp
            src/welle-pi/input_queue.cpp
            src/welle-pi/plugin_loader.cpp
        )
        target_include_directories(input_plugin_tests PRIVATE src/welle-pi)
        target_compile_options(input_plugin_tests PRIVATE -UNDEBUG)
        target_link_libraries(input_plugin_tests ${CMAKE_DL_LIBS} Threads::Threads)
        add_dependencies(input_plugin_tests welle-pi-example)
        add_test(NAME unit.input_plugin COMMAND input_plugin_tests)
        set_tests_properties(unit.input_plugin PROPERTIES LABELS unit)

        add_executable(display_plugin_tests
            src/tests/display_plugin_tests.cpp
            src/welle-pi/plugin_display.cpp
            src/welle-pi/plugin_loader.cpp
        )
        target_include_directories(display_plugin_tests PRIVATE src/welle-pi)
        target_compile_options(display_plugin_tests PRIVATE -UNDEBUG)
        target_link_libraries(display_plugin_tests ${CMAKE_DL_LIBS})
        add_dependencies(display_plugin_tests welle-pi-example)
        add_test(NAME unit.display_plugin COMMAND display_plugin_tests)
        set_tests_properties(unit.display_plugin PROPERTIES LABELS unit)

        add_executable(volume_tests
            src/tests/volume_tests.cpp
            src/welle-pi/volume.cpp
        )
        target_include_directories(volume_tests PRIVATE src/welle-pi)
        target_compile_options(volume_tests PRIVATE -UNDEBUG)
        target_link_libraries(volume_tests ${ALSA_LIBRARIES})
        add_test(NAME unit.volume COMMAND volume_tests)
        set_tests_properties(unit.volume PROPERTIES LABELS unit)

        add_executable(config_tests
            src/tests/config_tests.cpp
            src/welle-pi/config_manager.cpp
        )
        target_include_directories(config_tests PRIVATE src/welle-pi)
        target_compile_options(config_tests PRIVATE -UNDEBUG)
        add_test(NAME unit.config COMMAND config_tests)
        set_tests_properties(unit.config PROPERTIES LABELS unit)

        add_executable(options_tests
            src/tests/options_tests.cpp
            src/welle-pi/options.cpp
        )
        target_include_directories(options_tests PRIVATE src/welle-pi)
        target_compile_options(options_tests PRIVATE -UNDEBUG)
        add_test(NAME unit.options COMMAND options_tests)
        set_tests_properties(unit.options PROPERTIES LABELS unit)
    endif()
    if(UNIX AND NOT APPLE OR NOT WITH_APP_BUNDLE)
        INSTALL (TARGETS ${piExecutableName} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        INSTALL (FILES src/welle-pi/doc/man/welle-pi.1 DESTINATION ${CMAKE_INSTALL_MANDIR}/man1/)

        # The unit is installed, not enabled: systemctl enable welle-pi is the
        # admin's decision. systemd reads /usr/lib and /usr/local/lib, never
        # CMAKE_INSTALL_LIBDIR (lib64), so "lib" is deliberate here.
        set(WELLE_PI_SYSTEMD_UNIT_DIR "lib/systemd/system" CACHE PATH "Directory for the welle-pi systemd unit")
        if(NOT WELLE_PI_SYSTEMD_UNIT_DIR)
            set(WELLE_PI_SYSTEMD_UNIT_DIR "lib/systemd/system")
        endif()
        INSTALL (FILES scripts/welle-pi.service DESTINATION ${WELLE_PI_SYSTEMD_UNIT_DIR})

        # for plugins built elsewhere
        INSTALL (FILES src/welle-pi/plugin.h src/welle-pi/input_plugin.h src/welle-pi/display_plugin.h
                 DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/welle-pi)
    endif()
endif()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/cmake_uninstall.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake"
    IMMEDIATE @ONLY)

add_custom_target(uninstall
    COMMAND ${CMAKE_COMMAND} -P ${CMAKE_CURRENT_BINARY_DIR}/cmake_uninstall.cmake)

if(BUILD_TESTS)
    add_subdirectory(src/tests)
endif()

if(Qt6Core_FOUND)
  if(BUILD_WELLE_IO)
    qt_finalize_target(welle-io)
  endif()
  if(CMAKE_VERSION VERSION_LESS "3.19")
    message("since CMAKE_VERSION=${CMAKE_VERSION}, add qt6_finalize_project")
    qt6_finalize_project()
  endif()
endif()
