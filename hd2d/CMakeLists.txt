# Renderer of the optional 3D graphics. Does not depend on the client, requires OpenGL 4.1, OpenGL ES 3.2 or, on Apple devices, Metal
file(GLOB hd2d_SRCS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.h ${CMAKE_CURRENT_SOURCE_DIR}/apple/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/apple/*.h)
if(APPLE)
	set(hd2d_OBJC ${CMAKE_CURRENT_SOURCE_DIR}/apple/MetalGl.mm)
	if(NOT IOS)
		list(APPEND hd2d_OBJC ${CMAKE_CURRENT_SOURCE_DIR}/apple/GlSurface.mm)
	endif()
	set_source_files_properties(${hd2d_OBJC} PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
	list(APPEND hd2d_SRCS ${hd2d_OBJC})
endif()
add_library(hd2d STATIC ${hd2d_SRCS})
target_compile_features(hd2d PUBLIC cxx_std_20)
target_include_directories(hd2d PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
if(MSVC)
	target_compile_options(hd2d PRIVATE /utf-8 /wd4244 /wd4305 /wd4267 /wd4018 /wd4996)
	target_compile_definitions(hd2d PRIVATE _USE_MATH_DEFINES NOMINMAX)
endif()
if(ANDROID)
	target_link_libraries(hd2d PUBLIC GLESv3)
else()
	target_include_directories(hd2d SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/khronos)
endif()
if(APPLE)
	target_link_libraries(hd2d PUBLIC
		"-framework CoreVideo"
		"-framework Foundation"
		"-framework IOSurface"
		"-framework Metal"
		"-framework QuartzCore"
	)
	if(NOT IOS)
		target_link_libraries(hd2d PUBLIC "-framework OpenGL")
	endif()
endif()
vcmi_set_output_dir(hd2d "")
