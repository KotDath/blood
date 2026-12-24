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
    members: ["std", "pkg/abi", "pkg/verify", "pkg/ui", "pkg/ui/authority", "pkg/ui/doc",
              "pkg/ui/handoff", "pkg/ui/render_plan", "pkg/ui/tokens", "pkg/ui/aurora"]
}
]=])
file(COPY "${root}/std" DESTINATION "${stage}" FILES_MATCHING PATTERN "*.blood")
file(COPY "${root}/pkg/abi" "${root}/pkg/verify" "${root}/pkg/ui" DESTINATION "${stage}/pkg"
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
    if("${ARGV3}" STREQUAL "REPLACE")
        string(REPLACE "${anchor}" "${code}" src "${src}")
    else()
        string(REPLACE "${anchor}" "${code}\n${anchor}" src "${src}")
    endif()
    file(WRITE "${path}" "${src}")
endfunction()
# ui.run otherwise polls at 16 ms even when there is no animation or timer.
# Wayland, post_event, fd watches, scroll inertia and key repeat interrupt poll.
insert_before(window/run.blood "                sh.poll_window(wait_ms, mut into, mut w, text)" [=[                let delay = if wait_ms == 16u64 && !w.wants_frame() { 500u64 } else { wait_ms }
                sh.poll_window(delay, mut into, mut w, text)]=] REPLACE)
insert_before(host/abi.blood "    fn set_ime_cursor(" [=[    fn aurora_surrounding(host: u64, text: [u8], caret: u64, anchor: u64) -> u64 = "blood_ui_aurora_surrounding"]=])
insert_before(host/abi.blood "    fn set_ime_cursor(" [=[    fn aurora_dialog(op: u64, mut out: [u8]) -> i32 = "blood_ui_aurora_dialog"
    fn aurora_share(name: [u8], text: [u8]) -> u64 = "blood_ui_aurora_share"
    fn aurora_primary() -> u64 = "blood_ui_aurora_primary"
    fn aurora_effects(host: u64, opacity_milli: u64, radius_pt: u64) -> u64 = "blood_ui_aurora_effects"]=])
insert_before(window/run.blood "    sh.flush_with_anim(bytes," [=[    flush_ime(mut sh)
    ui.engine.aurora_sync_field(w, sh.core.host_handle())]=])
configure_file("${CMAKE_CURRENT_LIST_DIR}/surrounding.blood.in" "${stage}/pkg/ui/slab/aurora_context.blood" COPYONLY)
if(AURORA_SHOWCASE)
    set(AURORA_SOURCE "${root}/pkg/ui/examples/smoke.blood")
    set(AURORA_RUN ui.smoke.run)
    set(AURORA_NAME showcase)
endif()
if(AURORA_APP_DIR)
    set(example app)
    set(pkg "${stage}/pkg/ui/aurora")
    file(REMOVE "${pkg}/counter.blood" "${pkg}/counter_tests.blood")
    file(GLOB files "${AURORA_APP_DIR}/*.blood")
    foreach(src IN LISTS files)
        get_filename_component(name "${src}" NAME)
        if(name MATCHES "^(ime|package|entry)\\.blood$")
            message(FATAL_ERROR "Reserved filename ${name}")
        endif()
        configure_file("${src}" "${pkg}/${name}" COPYONLY)
    endforeach()
    file(READ "${pkg}/package.blood" package)
    string(REPLACE "caps: []" "caps: [${AURORA_CAPS}]" package "${package}")
    file(WRITE "${pkg}/package.blood" "${package}")
    string(REPLACE ".Fs" "std.sys.SystemFs" layers "${AURORA_CAPS}")
    string(REPLACE ".Env" "std.sys.SystemEnv" layers "${layers}")
    string(REPLACE ".Clock" "std.sys.Clock.Live" layers "${layers}")
    if(layers)
        set(layers ", ${layers}")
    endif()
    string(CONFIGURE [=[
namespace ui.aurora

@export("blood_aurora_app")
pub fn app_entry(width: f32, height: f32) -> u8 {
    provide { ui.WindowHost@layers@ } { run(width, height) }
}
]=] entry @ONLY)
    file(WRITE "${pkg}/entry.blood" "${entry}")
elseif(AURORA_SOURCE)
    if(NOT AURORA_NAME MATCHES "^[a-z][a-z0-9_]*$" OR
       NOT AURORA_RUN MATCHES "^[A-Za-z_][A-Za-z0-9_]*(\\.[A-Za-z_][A-Za-z0-9_]*)+$")
        message(FATAL_ERROR "Pass AURORA_SOURCE, AURORA_NAME and a qualified AURORA_RUN function")
    endif()
    set(example "${AURORA_NAME}")
    file(REMOVE "${stage}/pkg/ui/aurora/counter.blood")
    set(index 0)
    foreach(source IN LISTS AURORA_SOURCE)
        configure_file("${source}" "${stage}/pkg/ui/aurora/app${index}.blood" COPYONLY)
        math(EXPR index "${index}+1")
    endforeach()
    string(CONFIGURE [=[
namespace ui.aurora

@export("blood_aurora_@AURORA_NAME@")
pub fn app_entry(width: f32, height: f32) -> u8 needs { ui.WindowHost } {
    let _ = width
    let _ = height
    @AURORA_RUN@()
}
]=] entry @ONLY)
    file(WRITE "${stage}/pkg/ui/aurora/entry.blood" "${entry}")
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
if(AURORA_TEST)
    execute_process(COMMAND "${BLOOD}" test pkg/ui/aurora/
        WORKING_DIRECTORY "${stage}" RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
        message(FATAL_ERROR "Application tests failed: ${result}")
    endif()
endif()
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
if(AURORA_RESULT)
    file(WRITE "${AURORA_RESULT}" "${archive}")
endif()
file(REMOVE_RECURSE "${stage}")
message(STATUS "Link this archive in the Aurora SDK: ${archive}")
