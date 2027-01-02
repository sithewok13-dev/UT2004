ut_module(SDLDrv SHARED SOURCES SDLClient.cpp SDLDrv.cpp SDLViewport.cpp SDLAutoTestLinux.cpp DEPS Engine SDL3::SDL3)
# GamepadMotion.hpp uses std::clamp.
set_target_properties(SDLDrv PROPERTIES CXX_STANDARD 17)
if(IOS)
  # The touch overlay (the owner's DOOM port's, iOS/touch/IOSTouch.m) and UT2004's side of it.
  # Objective-C with ARC, kept apart from the engine's compile flags. The CAMERA's photos too
  # (IOSCapture, IOSPhotos.mm: Objective-C++).
  enable_language(OBJC OBJCXX)
  add_library(iostouch STATIC ${CMAKE_SOURCE_DIR}/iOS/touch/IOSTouch.m ${CMAKE_SOURCE_DIR}/iOS/touch/IOSAudioSession.m
    ${CMAKE_SOURCE_DIR}/iOS/touch/IOSCapture.cpp ${CMAKE_SOURCE_DIR}/iOS/touch/IOSPhotos.mm
    ${CMAKE_SOURCE_DIR}/iOS/touch/IOSAngle.cpp)
  target_include_directories(iostouch PUBLIC ${CMAKE_SOURCE_DIR}/iOS/touch)
  target_compile_options(iostouch PRIVATE $<$<COMPILE_LANGUAGE:OBJC,OBJCXX>:-fobjc-arc>)
  # IOSAngle.cpp: the game's GL context on ANGLE (OpenGL ES 3 on Metal).
  target_include_directories(iostouch PRIVATE ${GLES3_INCLUDE_DIR})
  target_link_libraries(iostouch PRIVATE SDL3::SDL3
    PUBLIC ${GLES_TARGET} "-framework Metal" "-framework UIKit" "-framework QuartzCore" "-framework CoreMotion" "-framework AudioToolbox" "-framework AVFoundation" "-framework Photos" "-framework ImageIO")
  target_sources(SDLDrv PRIVATE Src/SDLTouchIOS.cpp Src/SDLCameraIOS.cpp Src/SDLAutoTestIOS.cpp)
  target_link_libraries(SDLDrv PRIVATE iostouch)
endif()
