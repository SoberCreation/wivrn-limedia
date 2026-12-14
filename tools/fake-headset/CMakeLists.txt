# Stand-in headset for tests without the real one, see docs/fake-headset.md

if (NOT TARGET wivrn-common)
	message(FATAL_ERROR "WIVRN_BUILD_FAKE_HEADSET needs the common library, configure with WIVRN_BUILD_SERVER=ON")
endif()

find_package(CLI11 REQUIRED)
FetchContent_MakeAvailable(spdlog)

# The network class of the client is built from the client's own files. They are
# copied to the build folder so that their includes of "application.h" and
# "utils/i18n.h" find the replacements in shim/ instead of the client's headers,
# which need the whole client.
foreach(FILE wivrn_client.h wivrn_client.cpp)
	configure_file(${PROJECT_SOURCE_DIR}/client/${FILE} ${CMAKE_CURRENT_BINARY_DIR}/client/${FILE} COPYONLY)
endforeach()

add_executable(fake-headset
	main.cpp
	${CMAKE_CURRENT_BINARY_DIR}/client/wivrn_client.cpp
)

# BEFORE: common/ has an application.h of its own
target_include_directories(fake-headset BEFORE PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/shim
	${CMAKE_CURRENT_BINARY_DIR}/client
)

target_link_libraries(fake-headset PRIVATE wivrn-common CLI11::CLI11 spdlog::spdlog)
if (TARGET xrt-external-openxr)
	target_link_libraries(fake-headset PRIVATE xrt-external-openxr)
endif()

target_compile_options(fake-headset PRIVATE -Wall -Wextra -pedantic -Wno-missing-field-initializers -Wno-unused-parameter -Wno-comment -Wno-sign-compare)
if (WIVRN_WERROR)
	target_compile_options(fake-headset PRIVATE -Werror)
endif()
