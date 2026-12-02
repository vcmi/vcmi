set(modelAI_SRCS
		BattleOptions.cpp
		ChatObservation.cpp
		DecisionOptions.cpp
		ModelAI.cpp
		PromptLibrary.cpp
		ScriptedPolicy.cpp
		Transcript.cpp
)

set(modelAI_HEADERS
		StdInc.h

		BattleOptions.h
		ChatObservation.h
		DecisionOptions.h
		ModelAI.h
		PromptLibrary.h
		ScriptedPolicy.h
		Transcript.h
)

assign_source_group(${modelAI_SRCS} ${modelAI_HEADERS})

# Adventure AI played by AI models through a router (lib/ai), on the shared AI core
add_library(ModelAI OBJECT ${modelAI_SRCS} ${modelAI_HEADERS})
target_compile_definitions(ModelAI PRIVATE VCMI_DLL=1)

target_include_directories(ModelAI PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(ModelAI PRIVATE vcmiMain)

vcmi_set_output_dir(ModelAI "AI")
enable_pch(ModelAI)
