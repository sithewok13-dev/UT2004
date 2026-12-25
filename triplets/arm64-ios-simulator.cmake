# arm64-ios.cmake for the iOS Simulator on Apple silicon Macs (the ios-sim-arm64 preset).
set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME iOS)
set(VCPKG_OSX_SYSROOT iphonesimulator)
set(VCPKG_OSX_DEPLOYMENT_TARGET 18.0)
set(VCPKG_BUILD_TYPE release)
if(PORT STREQUAL "sdl3")
  set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF)
endif()
# OpenSSL's own arm64 iOS target (ios64-xcrun) adds -mios-version-min, which makes device objects
# whatever the sysroot; the target triple overrides it, so the library links into a simulator app.
if(PORT STREQUAL "openssl")
  set(VCPKG_C_FLAGS "-target arm64-apple-ios18.0-simulator")
  set(VCPKG_CXX_FLAGS "-target arm64-apple-ios18.0-simulator")
endif()
