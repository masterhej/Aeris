cmake_minimum_required(VERSION 3.24)
project(Aeris VERSION 1.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
  add_compile_options(/utf-8)
endif()

option(AERIS_SANITIZERS "Enable address and undefined behavior sanitizers" OFF)
option(AERIS_FUZZ "Build libFuzzer parser target (Clang)" OFF)
set(NUSKI_SOURCE_DIR "" CACHE PATH "Path to a local Nuski checkout")

find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_package(OpenSSL 3.0 REQUIRED)
find_package(ZXing CONFIG REQUIRED)
if(ZXing_VERSION VERSION_LESS 2.2)
  message(FATAL_ERROR "ZXing-C++ 2.2 or newer is required")
endif()

if(NOT DEFINED VCPKG_TARGET_TRIPLET)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(SODIUM REQUIRED IMPORTED_TARGET libsodium>=1.0.18)
  pkg_check_modules(ZIP REQUIRED IMPORTED_TARGET libzip>=1.7)
endif()
if(TARGET PkgConfig::SODIUM)
  set(SODIUM_TARGET PkgConfig::SODIUM)
else()
  find_package(unofficial-sodium CONFIG REQUIRED)
  set(SODIUM_TARGET unofficial-sodium::sodium)
endif()
if(TARGET PkgConfig::ZIP)
  set(ZIP_TARGET PkgConfig::ZIP)
else()
  find_package(libzip CONFIG REQUIRED)
  set(ZIP_TARGET libzip::zip)
endif()

# Discover Nuski: installed SDK -> explicit NUSKI_SOURCE_DIR -> sibling ../nuski -> pinned FetchContent.
find_package(Nuski CONFIG QUIET COMPONENTS core gfx window gpu ui desktop agent)
if(NOT Nuski_FOUND)
  if(NOT NUSKI_SOURCE_DIR AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../nuski/CMakeLists.txt")
    set(NUSKI_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../nuski")
  endif()
  set(NUSKI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  set(NUSKI_BUILD_GALLERY OFF CACHE BOOL "" FORCE)
  set(NUSKI_INSTALL OFF CACHE BOOL "" FORCE)
  if(NUSKI_SOURCE_DIR AND EXISTS "${NUSKI_SOURCE_DIR}/CMakeLists.txt")
    add_subdirectory("${NUSKI_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/nuski" EXCLUDE_FROM_ALL)
  else()
    include(FetchContent)
    FetchContent_Declare(Nuski
      GIT_REPOSITORY https://github.com/cyberfracture/nuski.git
      GIT_TAG 64dff750aa1cbb823f0f6cfb69da914afec91b78 # v0.1.0 + macOS 13 charconv & JsonObjectBox fixes
    )
    FetchContent_MakeAvailable(Nuski)
  endif()
endif()
if(NOT DEFINED Nuski_VERSION)
  set(Nuski_VERSION "0.1.0")
endif()

# Core embedded resources (app icon + GPL-3.0 LICENSE + THIRD_PARTY_NOTICES.md)
set(AERIS_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(AERIS_ASSETS_H "${AERIS_GEN_DIR}/aeris_assets.h")
set(AERIS_ASSETS_CPP "${AERIS_GEN_DIR}/aeris_assets.cpp")
add_custom_command(
  OUTPUT "${AERIS_ASSETS_H}" "${AERIS_ASSETS_CPP}"
  COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed-assets.py"
    --icon "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/aeris-256.png"
    --license "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    --notices "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    --out-dir "${AERIS_GEN_DIR}"
  DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/scripts/embed-assets.py"
    "${CMAKE_CURRENT_SOURCE_DIR}/assets/icons/aeris-256.png"
    "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE"
    "${CMAKE_CURRENT_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
  COMMENT "Generating embedded Aeris core assets"
  VERBATIM
)

# Deterministic uncompressed brands.pak archive (catalog.json + 2,964 brand PNGs)
set(AERIS_BRANDS_PAK "${CMAKE_CURRENT_BINARY_DIR}/brands.pak")
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/assets/brands/catalog.json")
  add_custom_command(
    OUTPUT "${AERIS_BRANDS_PAK}"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/pack-brands.py"
      --brands-dir "${CMAKE_CURRENT_SOURCE_DIR}/assets/brands"
      --output "${AERIS_BRANDS_PAK}"
    DEPENDS
      "${CMAKE_CURRENT_SOURCE_DIR}/scripts/pack-brands.py"
      "${CMAKE_CURRENT_SOURCE_DIR}/assets/brands/catalog.json"
    COMMENT "Packing deterministic brands.pak"
    VERBATIM
  )
  add_custom_target(aeris_brands_pak ALL DEPENDS "${AERIS_BRANDS_PAK}")
endif()

# Layer 1: Pure C++20 core (crypto, UTF-8, Entry, OtpEngine, paths)
add_library(aeris_core STATIC
  src/core/crypto.cpp
  src/core/entry.cpp
  src/core/otp.cpp
  src/core/paths.cpp
  src/core/utf8.cpp
)
target_include_directories(aeris_core PUBLIC src)
target_link_libraries(aeris_core PUBLIC OpenSSL::Crypto ${SODIUM_TARGET})
if(WIN32)
  target_link_libraries(aeris_core PRIVATE shell32 ole32)
endif()
target_compile_definitions(aeris_core PUBLIC
  AERIS_VERSION="${PROJECT_VERSION}"
  AERIS_BUILD_BRANDS_PAK="${AERIS_BRANDS_PAK}"
)

# Layer 2: Import adapters (all 9 formats + QR PNG/JPEG + Raivo ZIP)
add_library(aeris_import STATIC
  src/import/binary_formats.cpp
  src/import/csv.cpp
  src/import/google.cpp
  src/import/helpers.cpp
  src/import/importer.cpp
  src/import/json_formats.cpp
  src/import/migration.cpp
)
target_include_directories(aeris_import PUBLIC src)
target_link_libraries(aeris_import PUBLIC aeris_core Nuski::core Nuski::gfx ${ZIP_TARGET} ZXing::ZXing)

# Layer 3: Encrypted vault, atomic disk files, native OS keyring, appearance preferences
set(AERIS_STORAGE_SOURCES
  src/storage/files.cpp
  src/storage/keychain.cpp
  src/storage/vault.cpp
)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/storage/prefs.cpp")
  list(APPEND AERIS_STORAGE_SOURCES src/storage/prefs.cpp)
endif()
add_library(aeris_storage STATIC ${AERIS_STORAGE_SOURCES})
target_include_directories(aeris_storage PUBLIC src)
target_link_libraries(aeris_storage PUBLIC aeris_core Nuski::core)
if(APPLE)
  target_link_libraries(aeris_storage PRIVATE "-framework Security" "-framework CoreFoundation")
elseif(WIN32)
  target_link_libraries(aeris_storage PRIVATE advapi32)
endif()

# Layer 4a: Nuski UI components (themes, identity, brand store, icons, clipboard, model, AccountView)
set(AERIS_UI_CORE_SOURCES
  src/ui/account_view.cpp
  src/ui/accounts.cpp
  src/ui/appearance.cpp
  src/ui/brands.cpp
  src/ui/clipboard.cpp
  src/ui/icons.cpp
  src/ui/identity.cpp
)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/account_paint.cpp")
  list(APPEND AERIS_UI_CORE_SOURCES src/ui/account_paint.cpp)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/account_delegate.cpp")
  list(APPEND AERIS_UI_CORE_SOURCES src/ui/account_delegate.cpp)
endif()
add_library(aeris_ui_core STATIC ${AERIS_UI_CORE_SOURCES})
target_include_directories(aeris_ui_core PUBLIC src)
target_link_libraries(aeris_ui_core PUBLIC aeris_core Nuski::ui Nuski::agent ${ZIP_TARGET})
if(TARGET aeris_brands_pak)
  add_dependencies(aeris_ui_core aeris_brands_pak)
endif()

# Layer 4b: Main Window & embedded resources
add_library(aeris_ui STATIC
  src/ui/window.cpp
  src/ui/window_appearance.cpp
  src/ui/window_dialogs.cpp
  src/ui/window_order.cpp
  "${AERIS_ASSETS_CPP}"
)
target_include_directories(aeris_ui PUBLIC src "${AERIS_GEN_DIR}")
target_link_libraries(aeris_ui PUBLIC aeris_ui_core aeris_import aeris_storage Nuski::gpu Nuski::desktop)

# Main desktop executable
add_executable(aeris WIN32 MACOSX_BUNDLE src/main.cpp)
target_link_libraries(aeris PRIVATE aeris_ui)
if(MSVC)
  target_link_options(aeris PRIVATE /ENTRY:mainCRTStartup)
endif()
set_target_properties(aeris PROPERTIES
  MACOSX_BUNDLE_GUI_IDENTIFIER com.cyberfracture.aeris
  MACOSX_BUNDLE_BUNDLE_NAME Aeris
  MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
  MACOSX_BUNDLE_ICON_FILE aeris.icns
)
if(APPLE)
  target_sources(aeris PRIVATE assets/aeris.icns)
  set_source_files_properties(assets/aeris.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
endif()
if(WIN32)
  configure_file(packaging/windows/aeris.rc.in ${CMAKE_CURRENT_BINARY_DIR}/aeris.rc @ONLY)
  target_sources(aeris PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/aeris.rc)
endif()

foreach(target aeris_core aeris_import aeris_storage aeris_ui_core aeris_ui aeris)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W4)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  endif()
endforeach()

if(AERIS_SANITIZERS OR AERIS_FUZZ)
  foreach(target aeris_core aeris_import aeris_storage aeris_ui_core aeris_ui aeris)
    target_compile_options(${target} PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
    target_link_options(${target} PUBLIC -fsanitize=address,undefined)
  endforeach()
endif()

include(CTest)
if(BUILD_TESTING)
  foreach(nuski_dir IN LISTS NUSKI_SOURCE_DIR nuski_SOURCE_DIR)
    if(nuski_dir AND EXISTS "${nuski_dir}/tests/fixtures/test_sans.ttf")
      configure_file("${nuski_dir}/tests/fixtures/test_sans.ttf" test_sans.ttf COPYONLY)
      break()
    endif()
  endforeach()
  set(AERIS_FIXTURE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures" CACHE PATH "Path to synthetic test fixtures")

  add_executable(test_core tests/test_core.cpp)
  target_link_libraries(test_core PRIVATE aeris_core)
  add_test(NAME core COMMAND test_core)
  set_tests_properties(core PROPERTIES TIMEOUT 60)

  add_executable(test_import tests/test_import.cpp)
  target_link_libraries(test_import PRIVATE aeris_import)
  target_compile_definitions(test_import PRIVATE FIXTURE_DIR="${AERIS_FIXTURE_DIR}")
  add_test(NAME import COMMAND test_import)
  set_tests_properties(import PROPERTIES TIMEOUT 60)

  add_executable(test_storage tests/test_storage.cpp)
  target_link_libraries(test_storage PRIVATE aeris_storage aeris_import)
  add_test(NAME storage COMMAND test_storage)
  set_tests_properties(storage PROPERTIES TIMEOUT 60)

  add_executable(keychain_probe tests/keychain_probe.cpp)
  target_link_libraries(keychain_probe PRIVATE aeris_storage)
  if(UNIX AND NOT APPLE)
    add_test(NAME keyring_unavailable COMMAND keychain_probe --expect-unavailable)
    set_tests_properties(keyring_unavailable PROPERTIES TIMEOUT 60
      ENVIRONMENT "DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent-aeris-test-bus")
  endif()

  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/test_ui_core.cpp")
    add_executable(test_ui_core tests/test_ui_core.cpp)
    target_link_libraries(test_ui_core PRIVATE aeris_ui_core)
    add_test(NAME ui_core COMMAND test_ui_core)
    set_tests_properties(ui_core PROPERTIES TIMEOUT 120 ENVIRONMENT "AERIS_BRANDS_PAK=${AERIS_BRANDS_PAK}")
  endif()

  add_executable(bench_session tests/bench_session.cpp)
  target_link_libraries(bench_session PRIVATE aeris_ui)

  foreach(suite ui order)
    add_executable(test_${suite} tests/test_${suite}.cpp)
    target_link_libraries(test_${suite} PRIVATE aeris_ui)
    target_compile_definitions(test_${suite} PRIVATE FIXTURE_DIR="${AERIS_FIXTURE_DIR}")
    add_test(NAME ${suite} COMMAND test_${suite})
    set_tests_properties(${suite} PROPERTIES TIMEOUT 60 ENVIRONMENT "AERIS_BRANDS_PAK=${AERIS_BRANDS_PAK}")
  endforeach()
  if(AERIS_SANITIZERS OR AERIS_FUZZ)
    set_tests_properties(ui PROPERTIES TIMEOUT 180)
    if(TARGET test_ui_core)
      set_tests_properties(ui_core PROPERTIES TIMEOUT 120)
    endif()
  endif()
endif()

if(AERIS_FUZZ)
  target_compile_options(aeris_core PRIVATE -fsanitize=fuzzer-no-link)
  target_compile_options(aeris_import PRIVATE -fsanitize=fuzzer-no-link)
  add_executable(fuzz_import tests/fuzz_import.cpp)
  target_link_libraries(fuzz_import PRIVATE aeris_import)
  target_compile_options(fuzz_import PRIVATE -fsanitize=fuzzer)
  target_link_options(fuzz_import PRIVATE -fsanitize=fuzzer)
endif()

configure_file(packaging/dependencies.json.in dependencies.json @ONLY)

include(GNUInstallDirs)
install(TARGETS aeris BUNDLE DESTINATION . RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES LICENSE THIRD_PARTY_NOTICES.md DESTINATION ${CMAKE_INSTALL_DATADIR}/aeris)
install(DIRECTORY licenses/ DESTINATION ${CMAKE_INSTALL_DATADIR}/aeris/licenses OPTIONAL)
if(TARGET aeris_brands_pak)
  if(APPLE)
    install(FILES "${AERIS_BRANDS_PAK}" DESTINATION "Aeris.app/Contents/Resources")
  else()
    install(FILES "${AERIS_BRANDS_PAK}" DESTINATION ${CMAKE_INSTALL_DATADIR}/aeris)
  endif()
endif()
if(UNIX AND NOT APPLE)
  install(FILES packaging/linux/com.cyberfracture.aeris.desktop DESTINATION share/applications)
  install(FILES packaging/linux/com.cyberfracture.aeris.metainfo.xml DESTINATION share/metainfo)
  foreach(size 16 24 32 48 64 128 256 512)
    install(FILES assets/icons/aeris-${size}.png DESTINATION share/icons/hicolor/${size}x${size}/apps RENAME com.cyberfracture.aeris.png)
  endforeach()
endif()
