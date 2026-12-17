cmake_minimum_required(VERSION 3.27)
project(Polaris VERSION 0.1.0 LANGUAGES C CXX)
option(POLARIS_BUILD_NATIVE_TOOLS "Build the command-line entry point" ON)
option(POLARIS_BUILD_DESKTOP "Build the C++ Qt Widgets desktop" OFF)

function(polaris_compile target)
  target_compile_features(${target} PUBLIC cxx_std_17)
  if(MSVC)
    target_compile_options(${target} PRIVATE "$<$<CONFIG:Debug>:/Od>" "$<$<NOT:$<CONFIG:Debug>>:/O2>" /fp:strict /utf-8 /W4)
  else()
    target_compile_options(${target} PRIVATE -O3 -fno-fast-math -ffp-contract=off -Wall -Wextra)
  endif()
endfunction()

add_library(polaris_core STATIC Simulation/coordinate.cpp Simulation/dynamics.cpp
  Simulation/physics.cpp Simulation/integration.cpp Simulation/solver.cpp
  Simulation/logs.cpp Simulation/evaluation.cpp Design/barrowman.cpp)
set_target_properties(polaris_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(polaris_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
polaris_compile(polaris_core)

if(POLARIS_BUILD_NATIVE_TOOLS OR POLARIS_BUILD_DESKTOP)
  # Native/data/settings_schema.json is the canonical state definition.
  add_library(polaris_application STATIC Output/io.cpp Simulation/run_config.cpp GUI/state.cpp Simulation/request.cpp Simulation/sil_codes.cpp Simulation/sil_source.cpp Simulation/geomagnetic.cpp Simulation/monte_carlo.cpp Design/design.cpp)
  target_compile_definitions(polaris_application PUBLIC POLARIS_VERSION="${PROJECT_VERSION}" POLARIS_RESOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/Native/data")
  target_link_libraries(polaris_application PUBLIC polaris_core)
  target_include_directories(polaris_application SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty)
  polaris_compile(polaris_application)
  add_executable(polaris_native Native/main.cpp)
  target_link_libraries(polaris_native PRIVATE polaris_application)
  polaris_compile(polaris_native)
  add_custom_target(polaris_resources COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different "${CMAKE_CURRENT_SOURCE_DIR}/Native/data" "$<TARGET_FILE_DIR:polaris_native>/data")
  add_dependencies(polaris_native polaris_resources)
endif()

if(WIN32 AND POLARIS_BUILD_DESKTOP)
  add_executable(polaris_bundle_builder EXCLUDE_FROM_ALL Bundle/build.cpp)
  target_include_directories(polaris_bundle_builder PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_link_libraries(polaris_bundle_builder PRIVATE bcrypt cabinet)
  set_property(TARGET polaris_bundle_builder PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  polaris_compile(polaris_bundle_builder)
  set(POLARIS_BUNDLE_PAYLOAD "" CACHE FILEPATH "Compressed runtime for the single-file distribution")
  set(POLARIS_BUNDLE_MANIFEST "" CACHE FILEPATH "Manifest for the single-file distribution")
  if(POLARIS_BUNDLE_PAYLOAD AND POLARIS_BUNDLE_MANIFEST)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/polaris_bundle.rc" CONTENT
      "#pragma code_page(65001)\n201 RCDATA \"${POLARIS_BUNDLE_PAYLOAD}\"\n202 RCDATA \"${POLARIS_BUNDLE_MANIFEST}\"\n")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/polaris_bundle.rc" PROPERTIES
      OBJECT_DEPENDS "${POLARIS_BUNDLE_PAYLOAD};${POLARIS_BUNDLE_MANIFEST}")
    add_executable(polaris_single_file WIN32 EXCLUDE_FROM_ALL Bundle/launcher.cpp
      "${CMAKE_CURRENT_BINARY_DIR}/polaris_bundle.rc"
      "${CMAKE_CURRENT_BINARY_DIR}/polaris_version.rc"
      "${CMAKE_CURRENT_BINARY_DIR}/polaris_icon.rc")
    target_include_directories(polaris_single_file PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(polaris_single_file PRIVATE POLARIS_BUNDLE_VERSION_W=L"${PROJECT_VERSION}")
    target_link_libraries(polaris_single_file PRIVATE bcrypt cabinet shell32 ole32 uuid user32)
    set_target_properties(polaris_single_file PROPERTIES OUTPUT_NAME Polaris
      MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_link_options(polaris_single_file PRIVATE "/MANIFEST:EMBED" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/Bundle/app.manifest")
    polaris_compile(polaris_single_file)
  endif()
endif()

if(POLARIS_BUILD_DESKTOP)
  set(BUILD_SHARED_LIBS OFF CACHE BOOL "Static third-party model importer" FORCE)
  set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
  set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
  set(ASSIMP_BUILD_ZLIB ON CACHE BOOL "" FORCE)
  set(ASSIMP_BUILD_DRACO OFF CACHE BOOL "Polaris does not use Draco-compressed model import" FORCE)
  set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
  set(ASSIMP_BUILD_ALL_EXPORTERS_BY_DEFAULT OFF CACHE BOOL "" FORCE)
  set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)
  foreach(importer OBJ STL FBX GLTF BLEND)
    set(ASSIMP_BUILD_${importer}_IMPORTER ON CACHE BOOL "" FORCE)
  endforeach()
  add_subdirectory(ThirdParty/assimp EXCLUDE_FROM_ALL)
  file(GLOB zstd_common ThirdParty/zstd/lib/common/*.c)
  file(GLOB zstd_decompress ThirdParty/zstd/lib/decompress/*.c)
  add_library(polaris_zstd STATIC ${zstd_common} ${zstd_decompress})
  target_include_directories(polaris_zstd PUBLIC ThirdParty/zstd/lib)
  target_compile_definitions(polaris_zstd PRIVATE ZSTD_DISABLE_ASM)
  find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets Network Concurrent)
  get_filename_component(polaris_qt_prefix "${Qt6_DIR}/../../.." ABSOLUTE)
  add_library(polaris_desktop_services STATIC Simulation/environment.cpp Simulation/sil.cpp GUI/widgets.cpp Output/writer.cpp Output/custom_text.cpp GUI/GUI.cpp GUI/sil_page.cpp GUI/sil_widgets.cpp GUI/sil_presets.cpp GUI/sil_editor.cpp GUI/sil_files.cpp GUI/sil_libraries.cpp GUI/custom_output_dialog.cpp GUI/custom_run_dialog.cpp Simulation/run_simulation.cpp Simulation/custom_run.cpp Output/aggregate.cpp Design/export.cpp Output/animation.cpp Output/plots.cpp)
  target_compile_definitions(polaris_desktop_services PUBLIC QT_NO_KEYWORDS)
  target_compile_definitions(polaris_desktop_services PRIVATE POLARIS_CMAKE_COMMAND="${CMAKE_COMMAND}")
  target_link_libraries(polaris_desktop_services PUBLIC polaris_application Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Concurrent PRIVATE Qt6::CorePrivate)
  target_link_libraries(polaris_desktop_services PRIVATE assimp polaris_zstd zlibstatic)
  target_include_directories(polaris_desktop_services PRIVATE ThirdParty/assimp/contrib/zlib ${CMAKE_CURRENT_BINARY_DIR}/ThirdParty/assimp/contrib/zlib)
  polaris_compile(polaris_desktop_services)
  add_executable(polaris_desktop WIN32 GUI/main.cpp)
  target_link_libraries(polaris_desktop PRIVATE polaris_desktop_services)
  qt_add_resources(polaris_desktop "polaris_assets"
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/.."
    FILES "${CMAKE_CURRENT_SOURCE_DIR}/../Polaris_icon.ico")
  set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT polaris_desktop)
  set_target_properties(polaris_desktop PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    VS_DEBUGGER_ENVIRONMENT "_NO_DEBUG_HEAP=1\nPATH=$<TARGET_FILE_DIR:Qt6::Core>;%PATH%\nQT_PLUGIN_PATH=${Qt6_DIR}/../../../plugins")
  add_dependencies(polaris_desktop polaris_resources)
  polaris_compile(polaris_desktop)
  # Explicit install only: ordinary builds never stage a distribution or run checks.
  include(GNUInstallDirs)
  if(MSVC)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    # No deployed module imports ConcRT, the atomic-wait or the codecvt satellite DLLs (dumpbin /dependents).
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
    include(InstallRequiredSystemLibraries)
    list(FILTER CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS EXCLUDE REGEX "(concrt140|msvcp140_atomic_wait|msvcp140_codecvt_ids)\\.dll$")
    install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION ${CMAKE_INSTALL_BINDIR})
  endif()
  install(TARGETS polaris_desktop polaris_native RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES README.md Polaris_Technical_Specification.md DESTINATION .)
  install(FILES Simulation/README.md Simulation/SIL.md DESTINATION Simulation)
  install(FILES Output/README.md DESTINATION Output)
  install(FILES Bundle/README.md DESTINATION Bundle)
  install(FILES Design/README.md DESTINATION Design)
  install(DIRECTORY Native/data DESTINATION ${CMAKE_INSTALL_BINDIR})
  qt_generate_deploy_app_script(TARGET polaris_desktop OUTPUT_SCRIPT deploy_script
    NO_TRANSLATIONS NO_COMPILER_RUNTIME NO_UNSUPPORTED_PLATFORM_ERROR
    # Raster Widgets with the Fusion style and PNG output: no touch input, platform styles, network
    # reachability, GIF/JPEG readers, certificate-only/OpenSSL TLS backends or D3D shader compiler is needed.
    # qico stays for the window icon; qschannelbackend serves HTTPS terrain/map tiles.
    DEPLOY_TOOL_OPTIONS --no-system-dxc-compiler --no-system-d3d-compiler --skip-plugin-types generic,networkinformation,styles --exclude-plugins qgif,qjpeg,qcertonlybackend,qopensslbackend)
  install(SCRIPT ${deploy_script})
  install(FILES Simulation/NOTICE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/Polaris/Simulation)
  install(FILES Design/NOTICE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/Polaris/Design)
  install(FILES Simulation/data/NOTICE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/Polaris/data)
  install(FILES ThirdParty/assimp/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/assimp)
  install(FILES ThirdParty/nlohmann/LICENSE.MIT DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/nlohmann)
  install(FILES ThirdParty/zstd/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/zstd)
  install(FILES ThirdParty/assimp/contrib/zlib/README DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/zlib)
  install(FILES ThirdParty/Qt_NOTICE.md ThirdParty/Qt_LICENSES.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/Qt)
  file(GLOB polaris_qt_sbom "${polaris_qt_prefix}/sbom/qtbase-*.spdx" "${polaris_qt_prefix}/sbom/qtbase-*.spdx.json")
  if(polaris_qt_sbom)
    install(FILES ${polaris_qt_sbom} DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/Qt/sbom)
  endif()
endif()


if(WIN32 AND (POLARIS_BUILD_NATIVE_TOOLS OR POLARIS_BUILD_DESKTOP))
  enable_language(RC)
  file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/polaris_version.rc" CONTENT "#include <winver.h>
1 VERSIONINFO
FILEVERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0
PRODUCTVERSION ${PROJECT_VERSION_MAJOR},${PROJECT_VERSION_MINOR},${PROJECT_VERSION_PATCH},0
FILETYPE VFT_APP
BEGIN
 BLOCK \"StringFileInfo\"
 BEGIN
  BLOCK \"040904b0\"
  BEGIN
   VALUE \"CompanyName\", \"SPARK\"
   VALUE \"ProductName\", \"Polaris\"
   VALUE \"FileDescription\", \"Polaris Rocket Simulator\"
   VALUE \"FileVersion\", \"${PROJECT_VERSION}\"
   VALUE \"ProductVersion\", \"${PROJECT_VERSION}\"
  END
 END
 BLOCK \"VarFileInfo\"
 BEGIN
  VALUE \"Translation\", 0x0409, 1200
 END
END
")
  target_sources(polaris_native PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/polaris_version.rc")
  if(POLARIS_BUILD_DESKTOP)
    configure_file("${CMAKE_CURRENT_SOURCE_DIR}/../Polaris_icon.ico"
      "${CMAKE_CURRENT_BINARY_DIR}/Polaris_icon.ico" COPYONLY)
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/polaris_icon.rc"
      CONTENT "IDI_ICON1 ICON DISCARDABLE \"Polaris_icon.ico\"\n")
    target_sources(polaris_desktop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/polaris_version.rc")
    target_sources(polaris_desktop PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/polaris_icon.rc")
  endif()
endif()
