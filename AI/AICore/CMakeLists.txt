set(aiCore_SRCS
		AICoreJson.cpp
		ActionExecutor.cpp
		CoreAdventureAI.cpp
		GameReference.cpp
		OptionEnumerator.cpp
		PlayerView.cpp
		ServerStatus.cpp
)

set(aiCore_HEADERS
		StdInc.h

		AICoreJson.h
		ActionExecutor.h
		CoreAdventureAI.h
		GameReference.h
		OptionEnumerator.h
		PlayerView.h
		ServerStatus.h
)

assign_source_group(${aiCore_SRCS} ${aiCore_HEADERS})

# Shared core of the adventure AIs driven from outside the engine (ExternalAI, ModelAI)
add_library(AICore OBJECT ${aiCore_SRCS} ${aiCore_HEADERS})
target_compile_definitions(AICore PRIVATE VCMI_DLL=1)

target_include_directories(AICore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(AICore PRIVATE vcmiMain)

vcmi_set_output_dir(AICore "AI")
enable_pch(AICore)
