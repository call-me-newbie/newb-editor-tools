cmake_minimum_required(VERSION 3.16)
if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment version")
endif()
project(NewbEditorToolsOFX VERSION 2.0.0 LANGUAGES C CXX)
if(APPLE)
    enable_language(OBJCXX)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(USE_SYSTEM_OPENCV "Link against system-installed OpenCV instead of building minimal static OpenCV" OFF)
option(BUILD_OFX_TESTS "Build standalone C++ unit and OFX loader tests" ON)

# ---------------------------------------------------------------------------
# OpenCV dependency (minimal static core+imgproc+video by default = 0 runtime deps)
# ---------------------------------------------------------------------------
if(USE_SYSTEM_OPENCV)
    find_package(OpenCV REQUIRED COMPONENTS core imgproc video)
    set(DEFLICKER_OPENCV_LIBS opencv_core opencv_imgproc opencv_video)
else()
    set(OPENCV_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party/opencv")
    if(NOT EXISTS "${OPENCV_SRC_DIR}/CMakeLists.txt")
        message(FATAL_ERROR
            "Vendored OpenCV source not found at ${OPENCV_SRC_DIR}.\n"
            "Either run: git clone --depth 1 --branch 4.10.0 https://github.com/opencv/opencv.git third_party/opencv\n"
            "Or pass -DUSE_SYSTEM_OPENCV=ON to use a system OpenCV installation."
        )
    endif()

    # Build ONLY static core, imgproc, video with zero external GUI/codec/image deps
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_LIST "core,imgproc,video" CACHE STRING "" FORCE)
    set(BUILD_ZLIB ON CACHE BOOL "" FORCE)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_PERF_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(BUILD_DOCS OFF CACHE BOOL "" FORCE)
    set(BUILD_JAVA OFF CACHE BOOL "" FORCE)
    set(BUILD_opencv_apps OFF CACHE BOOL "" FORCE)
    set(BUILD_opencv_python2 OFF CACHE BOOL "" FORCE)
    set(BUILD_opencv_python3 OFF CACHE BOOL "" FORCE)
    set(BUILD_opencv_js OFF CACHE BOOL "" FORCE)
    set(BUILD_ITT OFF CACHE BOOL "" FORCE)

    set(WITH_IPP OFF CACHE BOOL "" FORCE)
    set(WITH_TBB OFF CACHE BOOL "" FORCE)
    set(WITH_OPENCL OFF CACHE BOOL "" FORCE)
    set(WITH_CUDA OFF CACHE BOOL "" FORCE)
    set(WITH_FFMPEG OFF CACHE BOOL "" FORCE)
    set(WITH_GSTREAMER OFF CACHE BOOL "" FORCE)
    set(WITH_V4L OFF CACHE BOOL "" FORCE)
    set(WITH_AVFOUNDATION OFF CACHE BOOL "" FORCE)
    set(WITH_MSMF OFF CACHE BOOL "" FORCE)
    set(WITH_DSHOW OFF CACHE BOOL "" FORCE)
    set(WITH_QT OFF CACHE BOOL "" FORCE)
    set(WITH_GTK OFF CACHE BOOL "" FORCE)
    set(WITH_VTK OFF CACHE BOOL "" FORCE)
    set(WITH_EIGEN OFF CACHE BOOL "" FORCE)
    set(WITH_LAPACK OFF CACHE BOOL "" FORCE)
    set(WITH_PROTOBUF OFF CACHE BOOL "" FORCE)
    set(WITH_ADE OFF CACHE BOOL "" FORCE)
    set(WITH_JPEG OFF CACHE BOOL "" FORCE)
    set(WITH_PNG OFF CACHE BOOL "" FORCE)
    set(WITH_TIFF OFF CACHE BOOL "" FORCE)
    set(WITH_WEBP OFF CACHE BOOL "" FORCE)
    set(WITH_OPENJPEG OFF CACHE BOOL "" FORCE)
    set(WITH_OPENEXR OFF CACHE BOOL "" FORCE)
    set(WITH_JASPER OFF CACHE BOOL "" FORCE)
    set(WITH_IMGCODEC_HDR OFF CACHE BOOL "" FORCE)
    set(WITH_IMGCODEC_SUNRASTER OFF CACHE BOOL "" FORCE)
    set(WITH_IMGCODEC_PXM OFF CACHE BOOL "" FORCE)
    set(WITH_IMGCODEC_PFM OFF CACHE BOOL "" FORCE)
    set(WITH_1394 OFF CACHE BOOL "" FORCE)
    set(WITH_QUIRC OFF CACHE BOOL "" FORCE)
    set(WITH_OBSENSOR OFF CACHE BOOL "" FORCE)
    set(WITH_FLATBUFFERS OFF CACHE BOOL "" FORCE)
    set(OPENCV_ENABLE_ALLOCATOR_STATS OFF CACHE BOOL "" FORCE)
    set(OPENCV_GENERATE_PKGCONFIG OFF CACHE BOOL "" FORCE)

    # On Windows MSVC, use dynamic CRT (/MD) matching OpenFX hosts
    if(MSVC)
        set(BUILD_WITH_STATIC_CRT OFF CACHE BOOL "" FORCE)
    endif()

    add_subdirectory("${OPENCV_SRC_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/opencv_build" EXCLUDE_FROM_ALL)
    set(DEFLICKER_OPENCV_LIBS opencv_core opencv_imgproc opencv_video)
    set(DEFLICKER_OPENCV_INCLUDES
        "${CMAKE_CURRENT_BINARY_DIR}"
        "${CMAKE_CURRENT_BINARY_DIR}/opencv_build"
        "${OPENCV_SRC_DIR}/include"
        "${OPENCV_SRC_DIR}/modules/core/include"
        "${OPENCV_SRC_DIR}/modules/imgproc/include"
        "${OPENCV_SRC_DIR}/modules/video/include"
    )
endif()

# ---------------------------------------------------------------------------
# Core algorithm libraries (shared between OFX suite and standalone tests)
# ---------------------------------------------------------------------------
set(DEFLICKER_CORE_SOURCES
    src/deflicker_core.cpp
    src/deflicker_core.hpp
    src/opencl_backend.cpp
    src/opencl_backend.hpp
)
if(APPLE)
    list(APPEND DEFLICKER_CORE_SOURCES
        src/metal_backend.mm
        src/metal_backend.hpp
    )
    set_source_files_properties(src/metal_backend.mm PROPERTIES
        COMPILE_FLAGS "-fno-objc-arc"
    )
endif()

add_library(deflicker_core STATIC ${DEFLICKER_CORE_SOURCES})
target_include_directories(deflicker_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    ${DEFLICKER_OPENCV_INCLUDES}
)
target_link_libraries(deflicker_core PUBLIC ${DEFLICKER_OPENCV_LIBS})
if(APPLE)
    target_link_libraries(deflicker_core PUBLIC "-framework Metal" "-framework Foundation")
elseif(UNIX)
    target_link_libraries(deflicker_core PUBLIC ${CMAKE_DL_LIBS})
endif()

if(MSVC)
    target_compile_definitions(deflicker_core PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(deflicker_core PRIVATE /O2 /W3)
else()
    target_compile_options(deflicker_core PRIVATE -O3 -Wall -Wextra -fvisibility=hidden)
endif()

set(OUTLINE_CORE_SOURCES
    src/outline_core.cpp
    src/outline_core.hpp
    src/outline_opencl.cpp
    src/outline_opencl.hpp
)
if(APPLE)
    list(APPEND OUTLINE_CORE_SOURCES
        src/outline_metal.mm
        src/outline_metal.hpp
    )
    set_source_files_properties(src/outline_metal.mm PROPERTIES
        COMPILE_FLAGS "-fobjc-arc"
    )
endif()

add_library(outline_core STATIC ${OUTLINE_CORE_SOURCES})
target_include_directories(outline_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    ${DEFLICKER_OPENCV_INCLUDES}
)
target_link_libraries(outline_core PUBLIC ${DEFLICKER_OPENCV_LIBS})
if(APPLE)
    target_link_libraries(outline_core PUBLIC "-framework Metal" "-framework Foundation")
elseif(UNIX)
    target_link_libraries(outline_core PUBLIC ${CMAKE_DL_LIBS})
endif()

if(MSVC)
    target_compile_definitions(outline_core PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(outline_core PRIVATE /O2 /W3)
else()
    target_compile_options(outline_core PRIVATE -O3 -Wall -Wextra -fvisibility=hidden)
endif()

set(SHOWCASE_CORE_SOURCES
    src/showcase_core.cpp
    src/showcase_core.hpp
    src/showcase_opencl.cpp
    src/showcase_opencl.hpp
)
if(APPLE)
    list(APPEND SHOWCASE_CORE_SOURCES
        src/showcase_metal.mm
        src/showcase_metal.hpp
    )
    set_source_files_properties(src/showcase_metal.mm PROPERTIES
        COMPILE_FLAGS "-fobjc-arc"
    )
endif()

add_library(showcase_core STATIC ${SHOWCASE_CORE_SOURCES})
target_include_directories(showcase_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    ${DEFLICKER_OPENCV_INCLUDES}
)
target_link_libraries(showcase_core PUBLIC ${DEFLICKER_OPENCV_LIBS})
if(APPLE)
    target_link_libraries(showcase_core PUBLIC "-framework Metal" "-framework Foundation")
elseif(UNIX)
    target_link_libraries(showcase_core PUBLIC ${CMAKE_DL_LIBS})
endif()

if(MSVC)
    target_compile_definitions(showcase_core PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(showcase_core PRIVATE /O2 /W3)
else()
    target_compile_options(showcase_core PRIVATE -O3 -Wall -Wextra -fvisibility=hidden)
endif()

add_library(preset_store STATIC
    src/preset_store.cpp
    src/preset_store.hpp
)
target_include_directories(preset_store PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
if(MSVC)
    target_compile_definitions(preset_store PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(preset_store PRIVATE /O2 /W3)
else()
    target_compile_options(preset_store PRIVATE -O3 -Wall -Wextra -fvisibility=hidden)
endif()

set(CTA_CORE_SOURCES
    src/cta_core.cpp
    src/cta_core.hpp
    src/cta_fonts.cpp
    src/cta_fonts.hpp
    src/cta_logos.cpp
    src/cta_logos.hpp
    src/cta_opencl.cpp
    src/cta_opencl.hpp
    src/file_dialog.hpp
)
if(APPLE)
    list(APPEND CTA_CORE_SOURCES
        src/cta_metal.mm
        src/cta_metal.hpp
        src/file_dialog_mac.mm
    )
    set_source_files_properties(src/cta_metal.mm src/file_dialog_mac.mm PROPERTIES
        COMPILE_FLAGS "-fobjc-arc"
    )
else()
    list(APPEND CTA_CORE_SOURCES
        src/file_dialog_other.cpp
    )
endif()

add_library(cta_core STATIC ${CTA_CORE_SOURCES})
target_include_directories(cta_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb"
    ${DEFLICKER_OPENCV_INCLUDES}
)
target_link_libraries(cta_core PUBLIC ${DEFLICKER_OPENCV_LIBS})
if(APPLE)
    target_link_libraries(cta_core PUBLIC "-framework Metal" "-framework Foundation" "-framework AppKit" "-framework UniformTypeIdentifiers")
elseif(WIN32)
    target_link_libraries(cta_core PUBLIC comdlg32)
elseif(UNIX)
    target_link_libraries(cta_core PUBLIC ${CMAKE_DL_LIBS})
endif()

if(MSVC)
    target_compile_definitions(cta_core PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
    target_compile_options(cta_core PRIVATE /O2 /W3)
else()
    target_compile_options(cta_core PRIVATE -O3 -Wall -Wextra -fvisibility=hidden)
endif()

# ---------------------------------------------------------------------------
# OpenFX Bundle Target (OS-Universal Standard Layout)
#   Newb Editor Tools.ofx.bundle/Contents/
#     Info.plist          (macOS)
#     MacOS/Newb Editor Tools.ofx
#     Win64/Newb Editor Tools.ofx
#     Linux-x86-64/Newb Editor Tools.ofx
#     Linux-aarch64/Newb Editor Tools.ofx
# ---------------------------------------------------------------------------
if(APPLE)
    set(OFX_ARCH_DIR "MacOS")
elseif(WIN32)
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(OFX_ARCH_DIR "Win64")
    else()
        set(OFX_ARCH_DIR "Win32")
    endif()
elseif(UNIX)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
        set(OFX_ARCH_DIR "Linux-aarch64")
    elseif(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(OFX_ARCH_DIR "Linux-x86-64")
    else()
        set(OFX_ARCH_DIR "Linux-x86")
    endif()
endif()

set(OFX_BUNDLE_NAME "Newb Editor Tools")
set(OFX_BUNDLE_ROOT "${CMAKE_CURRENT_BINARY_DIR}/${OFX_BUNDLE_NAME}.ofx.bundle")
set(OFX_BUNDLE_BIN_DIR "${OFX_BUNDLE_ROOT}/Contents/${OFX_ARCH_DIR}")
set(OFX_BINARY_FILE "${OFX_BUNDLE_BIN_DIR}/${OFX_BUNDLE_NAME}.ofx")

add_library(NewbEditorTools MODULE
    src/plugin_registry.cpp
    src/ofx_plugin.cpp
    src/outline_ofx.cpp
    src/showcase_ofx.cpp
    src/cta_ofx.cpp
)
target_include_directories(NewbEditorTools PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/third_party/openfx/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)
target_link_libraries(NewbEditorTools PRIVATE deflicker_core outline_core showcase_core cta_core preset_store)

set_target_properties(NewbEditorTools PROPERTIES
    PREFIX ""
    OUTPUT_NAME "${OFX_BUNDLE_NAME}"
    SUFFIX ".ofx"
    LIBRARY_OUTPUT_DIRECTORY "${OFX_BUNDLE_BIN_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${OFX_BUNDLE_BIN_DIR}"
)

# Handle multi-config generators (Visual Studio / Xcode) so binary lands cleanly in Contents/<Arch>/
foreach(CFG DEBUG RELEASE RELWITHDEBINFO MINSIZEREL)
    set_target_properties(NewbEditorTools PROPERTIES
        LIBRARY_OUTPUT_DIRECTORY_${CFG} "${OFX_BUNDLE_BIN_DIR}"
        RUNTIME_OUTPUT_DIRECTORY_${CFG} "${OFX_BUNDLE_BIN_DIR}"
    )
endforeach()

if(APPLE)
    target_compile_options(NewbEditorTools PRIVATE -O3 -Wall -Wextra -fvisibility=hidden)
    # Hide statically-linked OpenCV symbols so they never clash with DaVinci Resolve's internal OpenCV!
    target_link_options(NewbEditorTools PRIVATE
        -Wl,-exported_symbol,_OfxGetNumberOfPlugins
        -Wl,-exported_symbol,_OfxGetPlugin
    )
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
        "${OFX_BUNDLE_ROOT}/Contents/Info.plist"
        @ONLY
    )
elseif(WIN32)
    target_compile_options(NewbEditorTools PRIVATE /O2 /W3)
else()
    target_compile_options(NewbEditorTools PRIVATE -O3 -Wall -Wextra -fvisibility=hidden)
    # Hide internal OpenCV symbols on Linux as well so they never collide with Resolve's libs
    target_link_options(NewbEditorTools PRIVATE
        -Wl,--exclude-libs,ALL
    )
endif()

# Bundle standard OpenFX plugin icons in Contents/Resources/<pluginIdentifier>.png
set(OFX_DEFLICKER_ICON_SRC "${CMAKE_CURRENT_SOURCE_DIR}/installers/assets/icon_128.png")
set(OFX_OUTLINE_ICON_SRC "${CMAKE_CURRENT_SOURCE_DIR}/installers/assets/icon_outline_128.png")
set(OFX_SHOWCASE_ICON_SRC "${CMAKE_CURRENT_SOURCE_DIR}/installers/assets/icon_showcase_128.png")
set(OFX_CTA_ICON_SRC "${CMAKE_CURRENT_SOURCE_DIR}/installers/assets/icon_cta_128.png")
add_custom_command(TARGET NewbEditorTools POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${OFX_BUNDLE_ROOT}/Contents/Resources"
    COMMENT "Preparing OpenFX plugin Resources directory"
)
if(EXISTS "${OFX_DEFLICKER_ICON_SRC}")
    add_custom_command(TARGET NewbEditorTools POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OFX_DEFLICKER_ICON_SRC}"
            "${OFX_BUNDLE_ROOT}/Contents/Resources/org.simpledeflicker.ofx.SimpleDeflicker.png"
        COMMENT "Copying Simple Deflicker OpenFX icon into bundle Resources"
    )
endif()
if(EXISTS "${OFX_OUTLINE_ICON_SRC}")
    add_custom_command(TARGET NewbEditorTools POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OFX_OUTLINE_ICON_SRC}"
            "${OFX_BUNDLE_ROOT}/Contents/Resources/org.newbeditortools.ofx.SimpleOutlineFill.png"
        COMMENT "Copying Simple Outline & Fill OpenFX icon into bundle Resources"
    )
endif()
if(EXISTS "${OFX_SHOWCASE_ICON_SRC}")
    add_custom_command(TARGET NewbEditorTools POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OFX_SHOWCASE_ICON_SRC}"
            "${OFX_BUNDLE_ROOT}/Contents/Resources/org.newbeditortools.ofx.SimpleShowcase.png"
        COMMENT "Copying Simple Showcase OpenFX icon into bundle Resources"
    )
endif()
if(EXISTS "${OFX_CTA_ICON_SRC}")
    add_custom_command(TARGET NewbEditorTools POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${OFX_CTA_ICON_SRC}"
            "${OFX_BUNDLE_ROOT}/Contents/Resources/org.newbeditortools.ofx.SimpleCallToAction.png"
        COMMENT "Copying Simple CTA OpenFX icon into bundle Resources"
    )
endif()

# ---------------------------------------------------------------------------
# Standalone tests (math verification + dynamic OFX binary load check)
# ---------------------------------------------------------------------------
if(BUILD_OFX_TESTS)
    set(TEST_SOURCES tests/test_ofx.cpp)
    if(APPLE)
        list(APPEND TEST_SOURCES tests/test_metal.mm)
        set_source_files_properties(tests/test_metal.mm PROPERTIES
            COMPILE_FLAGS "-fno-objc-arc"
        )
    endif()
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_config.hpp.in"
        "${CMAKE_CURRENT_BINARY_DIR}/test_config.hpp"
        @ONLY
    )
    add_executable(test_ofx ${TEST_SOURCES})
    target_include_directories(test_ofx PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/openfx/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/src"
        "${CMAKE_CURRENT_BINARY_DIR}"
    )
    target_link_libraries(test_ofx PRIVATE deflicker_core outline_core showcase_core cta_core preset_store)
    if(UNIX AND NOT APPLE)
        target_link_libraries(test_ofx PRIVATE dl)
    endif()
endif()
