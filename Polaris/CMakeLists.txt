cmake_minimum_required(VERSION 3.27)
# <release>.<development>.<update>: development 0 is a release. Ordinary builds are the development version;
# build_polaris.ps1 -Version names the version of a package.
project(Polaris VERSION 0.1.1 LANGUAGES C CXX)
set(POLARIS_PACKAGE_VERSION "" CACHE STRING "Version of the package being built (empty: an ordinary build)")
if(POLARIS_PACKAGE_VERSION)
  set(polaris_version ${POLARIS_PACKAGE_VERSION})
  set(polaris_resources_path "")
  set(polaris_cmake_path "")
else()
  set(polaris_version ${PROJECT_VERSION})
  set(polaris_resources_path "${CMAKE_CURRENT_SOURCE_DIR}/Native/data")
  set(polaris_cmake_path "${CMAKE_COMMAND}")
endif()
if(NOT polaris_version MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)$")
  message(FATAL_ERROR "Invalid Polaris version: ${polaris_version}")
endif()
string(REPLACE "." "," polaris_version_numbers "${polaris_version},0")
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
  add_library(polaris_application STATIC Output/io.cpp Output/version.cpp Simulation/run_config.cpp GUI/state.cpp Simulation/request.cpp Simulation/sil_codes.cpp Simulation/sil_source.cpp Simulation/geomagnetic.cpp Simulation/monte_carlo.cpp Design/design.cpp)
  set_source_files_properties(Output/version.cpp PROPERTIES COMPILE_DEFINITIONS
    "POLARIS_VERSION=\"${polaris_version}\";POLARIS_RESOURCE_DIR=\"${polaris_resources_path}\";POLARIS_CMAKE_COMMAND=\"${polaris_cmake_path}\"")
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
  # Polaris.exe: static runtime and Windows DLLs only. Built for packages.
  add_executable(polaris_launcher WIN32 EXCLUDE_FROM_ALL Launcher/launcher.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/polaris_version.rc"
    "${CMAKE_CURRENT_BINARY_DIR}/polaris_icon.rc")
  target_include_directories(polaris_launcher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
  target_include_directories(polaris_launcher SYSTEM PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty)
  target_link_libraries(polaris_launcher PRIVATE bcrypt shell32 ole32 uuid user32)
  set_target_properties(polaris_launcher PROPERTIES OUTPUT_NAME Polaris
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  target_link_options(polaris_launcher PRIVATE "/MANIFEST:EMBED" "/MANIFESTINPUT:${CMAKE_CURRENT_SOURCE_DIR}/Launcher/app.manifest")
  polaris_compile(polaris_launcher)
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
  add_library(polaris_desktop_services STATIC Simulation/environment.cpp Simulation/sil.cpp GUI/widgets.cpp GUI/storage.cpp GUI/update.cpp Output/writer.cpp Output/custom_text.cpp GUI/GUI.cpp GUI/sil_page.cpp GUI/sil_widgets.cpp GUI/sil_presets.cpp GUI/sil_editor.cpp GUI/sil_files.cpp GUI/sil_libraries.cpp GUI/custom_output_dialog.cpp GUI/custom_run_dialog.cpp Simulation/run_simulation.cpp Simulation/custom_run.cpp Output/aggregate.cpp Design/export.cpp Output/animation.cpp Output/plots.cpp)
  target_compile_definitions(polaris_desktop_services PUBLIC QT_NO_KEYWORDS)
  target_link_libraries(polaris_desktop_services PUBLIC polaris_application Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Network Qt6::Concurrent PRIVATE Qt6::CorePrivate)
  target_link_libraries(polaris_desktop_services PRIVATE assimp polaris_zstd zlibstatic bcrypt shell32 ole32 uuid propsys)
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
  install(FILES Launcher/README.md DESTINATION Launcher)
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
FILEVERSION ${polaris_version_numbers}
PRODUCTVERSION ${polaris_version_numbers}
FILETYPE VFT_APP
BEGIN
 BLOCK \"StringFileInfo\"
 BEGIN
  BLOCK \"040904b0\"
  BEGIN
   VALUE \"CompanyName\", \"SPARK\"
   VALUE \"ProductName\", \"Polaris\"
   VALUE \"FileDescription\", \"Polaris Rocket Simulator\"
   VALUE \"FileVersion\", \"${polaris_version}\"
   VALUE \"ProductVersion\", \"${polaris_version}\"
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
