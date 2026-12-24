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
set(example counter)
# Extend only the Aurora copy of the service. The generated desktop C ABI
# remains unchanged. Refuse to build if the upstream hook moves.
function(insert_before file anchor code)
    set(path "${stage}/pkg/ui/${file}")
    file(READ "${path}" src)
    string(FIND "${src}" "${anchor}" first)
    string(FIND "${src}" "${anchor}" last REVERSE)
    if(first LESS 0 OR NOT first EQUAL last)
        message(FATAL_ERROR "Review Aurora IME hook in ${file}")
    endif()
    string(REPLACE "${anchor}" "${code}\n${anchor}" src "${src}")
    file(WRITE "${path}" "${src}")
endfunction()
insert_before(host/abi.blood "    fn set_ime_cursor(" [=[    fn aurora_surrounding(host: u64, text: [u8], caret: u64, anchor: u64) -> u64 = "blood_ui_aurora_surrounding"]=])
insert_before(window/run.blood "    sh.flush_with_anim(bytes," [=[    flush_ime(mut sh)
    ui.engine.aurora_sync_field(w, sh.core.host_handle())]=])
configure_file("${CMAKE_CURRENT_LIST_DIR}/surrounding.blood.in" "${stage}/pkg/ui/slab/aurora_context.blood" COPYONLY)
if(AURORA_SHOWCASE)
    set(example showcase)
    file(REMOVE "${stage}/pkg/ui/aurora/counter.blood")
    configure_file("${root}/pkg/ui/examples/smoke.blood" "${stage}/pkg/ui/aurora/smoke.blood" COPYONLY)
    file(WRITE "${stage}/pkg/ui/aurora/showcase.blood" [=[
namespace ui.aurora

@export("blood_aurora_showcase")
pub fn showcase(width: f32, height: f32) -> u8 needs { ui.WindowHost } {
    let _ = width
    let _ = height
    ui.smoke.run()
}
]=])
endif()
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
set(archive "${CMAKE_CURRENT_BINARY_DIR}/${example}-${TARGET_CPU}-${digest}.a")
configure_file("${stage}/core.a" "${archive}" COPYONLY)
file(REMOVE_RECURSE "${stage}")
message(STATUS "Link this archive in the Aurora SDK: ${archive}")
