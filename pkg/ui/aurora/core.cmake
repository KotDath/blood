# Build the freestanding UI archive in a separate workspace. The regular
# ui package links Linux desktop window hosts, which are supplied by the
# application on Aurora instead. Never edit the user's package manifest.
cmake_minimum_required(VERSION 3.18)
get_filename_component(root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
if(NOT TARGET_CPU MATCHES "^(x64|arm64)$")
    message(FATAL_ERROR "Pass -DTARGET_CPU=x64 or -DTARGET_CPU=arm64")
endif()
find_program(BLOOD blood REQUIRED)
string(RANDOM LENGTH 12 nonce)
set(stage "${CMAKE_CURRENT_BINARY_DIR}/blood-aurora-${TARGET_CPU}-${nonce}")
file(MAKE_DIRECTORY "${stage}/pkg/ui")
file(WRITE "${stage}/workspace.blood" [=[
Workspace {
    members: ["std", "pkg/abi", "pkg/ui", "pkg/ui/authority", "pkg/ui/doc",
              "pkg/ui/handoff", "pkg/ui/render_plan", "pkg/ui/tokens", "pkg/ui/aurora"]
}
]=])
file(COPY "${root}/std" DESTINATION "${stage}" FILES_MATCHING PATTERN "*.blood")
file(COPY "${root}/pkg/abi" "${root}/pkg/ui" DESTINATION "${stage}/pkg"
     FILES_MATCHING PATTERN "*.blood")
file(READ "${root}/pkg/ui/package.blood" manifest)
string(FIND "${manifest}" "        common: Link" start)
string(FIND "${manifest}" "    } }" end)
if(start LESS 0 OR end LESS start)
    message(FATAL_ERROR "Review pkg/ui/package.blood: FFI layout changed")
endif()
string(SUBSTRING "${manifest}" 0 ${start} prefix)
string(SUBSTRING "${manifest}" ${end} -1 suffix)
file(WRITE "${stage}/pkg/ui/package.blood" "${prefix}${suffix}")
execute_process(COMMAND "${BLOOD}" build ui.aurora --emit staticlib
    --target linux-${TARGET_CPU} -o "${stage}/core.a"
    WORKING_DIRECTORY "${stage}" RESULT_VARIABLE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "Blood archive build failed: ${result}")
endif()
# SDK bind mounts may retain a previous inode after an atomic replacement.
file(SHA256 "${stage}/core.a" digest)
set(archive "${CMAKE_CURRENT_BINARY_DIR}/counter-${TARGET_CPU}-${digest}.a")
configure_file("${stage}/core.a" "${archive}" COPYONLY)
file(REMOVE_RECURSE "${stage}")
message(STATUS "Link this archive in the Aurora SDK: ${archive}")
