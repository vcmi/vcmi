set(modelAI_SRCS
		ModelAI.cpp
		ScriptedPolicy.cpp
)

set(modelAI_HEADERS
		StdInc.h

		ModelAI.h
		ScriptedPolicy.h
)

assign_source_group(${modelAI_SRCS} ${modelAI_HEADERS})

# Adventure AI played by AI models through a router (lib/ai), on the shared AI core
add_library(ModelAI OBJECT ${modelAI_SRCS} ${modelAI_HEADERS})
target_compile_definitions(ModelAI PRIVATE VCMI_DLL=1)

target_include_directories(ModelAI PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ModelAI PRIVATE vcmiMain)

vcmi_set_output_dir(ModelAI "AI")
enable_pch(ModelAI)
