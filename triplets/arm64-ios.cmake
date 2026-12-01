set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
# The app is one executable, iOS only loads code from signed frameworks.
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_CMAKE_SYSTEM_NAME iOS)
set(VCPKG_OSX_SYSROOT iphoneos)
# Matches CMAKE_OSX_DEPLOYMENT_TARGET of the ios-arm64 preset (18: ANGLE's frameworks need it).
set(VCPKG_OSX_DEPLOYMENT_TARGET 18.0)
set(VCPKG_BUILD_TYPE release)
# The game draws with ANGLE (OpenGL ES on Metal, iOS/touch/IOSAngle.h). SDL without Apple's OpenGL ES,
# so nothing on the link line can take the gl* calls away from ANGLE's libGLESv2; SDL draws the
# splash with its Metal renderer.
if(PORT STREQUAL "sdl3")
  set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF)
endif()
