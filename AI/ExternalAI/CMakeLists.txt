set(externalAI_SRCS
		ExternalAI.cpp
)

set(externalAI_HEADERS
		StdInc.h

		ExternalAI.h
)

assign_source_group(${externalAI_SRCS} ${externalAI_HEADERS})

add_library(ExternalAI OBJECT ${externalAI_SRCS} ${externalAI_HEADERS})
target_compile_definitions(ExternalAI PRIVATE VCMI_DLL=1)

target_include_directories(ExternalAI PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ExternalAI PRIVATE vcmiMain)

vcmi_set_output_dir(ExternalAI "AI")
enable_pch(ExternalAI)
