if(NOT CREATOR_BUILD_TYPE)
	message(FATAL_ERROR "CREATOR_BUILD_TYPE variable must be set")
endif()

set(apkRelativeDir "build/outputs/apk/${CREATOR_BUILD_TYPE}")
set(realScriptPath "${CMAKE_BINARY_DIR}/apk_for_creator_${CREATOR_BUILD_TYPE}.cmake")

load_cache(. READ_WITH_PREFIX ""
	QT_VERSION_MAJOR
)
if(QT_VERSION_MAJOR GREATER_EQUAL 6)
	set(apkCreatorDir "${CMAKE_BINARY_DIR}/launcher/android-build/${apkRelativeDir}")
else()
	set(apkCreatorDir "${CMAKE_BINARY_DIR}/android-build/${apkRelativeDir}")
endif()

file(MAKE_DIRECTORY ${apkCreatorDir})
file(CONFIGURE OUTPUT ${realScriptPath} CONTENT [=[
	set(apkVcmiDir "../../../../vcmi-app/@apkRelativeDir@")
	file(CREATE_LINK "${apkVcmiDir}/vcmi-@CREATOR_BUILD_TYPE@.apk" "android-build-@CREATOR_BUILD_TYPE@.apk"
		COPY_ON_ERROR SYMBOLIC
	)
	file(CREATE_LINK "${apkVcmiDir}/output-metadata.json" "output-metadata.json"
		COPY_ON_ERROR SYMBOLIC
	)
]=] @ONLY)
execute_process(
	COMMAND ${CMAKE_COMMAND} -P ${realScriptPath}
	WORKING_DIRECTORY ${apkCreatorDir}
)
