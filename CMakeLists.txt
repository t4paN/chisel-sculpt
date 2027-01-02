cmake_minimum_required(VERSION 3.16)
project(chisel LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# An unset build type means -O0 — a silent several-times slowdown of all
# CPU-side mesh/brush code. Default to Release unless explicitly overridden.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    message(STATUS "CMAKE_BUILD_TYPE not set — defaulting to Release")
endif()

# ---------------------------------------------------------------------------
# GPU backend selection (WebGPU port — see ../webgpu-port-plan.md).
#   gl     : OpenGL 4.3 compute — the reference backend, builds today.
#   webgpu : Dawn (native) / Emscripten (web) WebGPU backend — under construction.
# Default stays `gl` so the native reference build is never broken during the port.
# ---------------------------------------------------------------------------
set(CHISEL_GPU_BACKEND "gl" CACHE STRING "GPU backend: gl | webgpu")
set_property(CACHE CHISEL_GPU_BACKEND PROPERTY STRINGS gl webgpu)
message(STATUS "Chisel GPU backend: ${CHISEL_GPU_BACKEND}")

if(NOT CHISEL_GPU_BACKEND STREQUAL "gl" AND NOT CHISEL_GPU_BACKEND STREQUAL "webgpu")
    message(FATAL_ERROR "CHISEL_GPU_BACKEND must be 'gl' or 'webgpu', got '${CHISEL_GPU_BACKEND}'")
endif()

# ---------------------------------------------------------------------------
# Embedded compute shaders. A build-time generator (cmake/embed_shaders.cmake)
# turns shaders/{glsl,wgsl}/* into one header exposing gpu::embedded_shader(name),
# so the gpu:: seam compiles the canonical kernels straight in (no runtime shader
# dir, no inline copy to drift). Regenerates when any shader changes.
# ---------------------------------------------------------------------------
set(CHISEL_GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")
set(CHISEL_SHADERS_HEADER "${CHISEL_GENERATED_DIR}/gpu_shaders_generated.h")
file(GLOB _CHISEL_GLSL CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/glsl/*.comp")
file(GLOB _CHISEL_WGSL CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/wgsl/*.wgsl")
add_custom_command(
    OUTPUT "${CHISEL_SHADERS_HEADER}"
    COMMAND ${CMAKE_COMMAND}
        -DGLSL_DIR=${CMAKE_CURRENT_SOURCE_DIR}/shaders/glsl
        -DWGSL_DIR=${CMAKE_CURRENT_SOURCE_DIR}/shaders/wgsl
        -DOUT=${CHISEL_SHADERS_HEADER}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
    DEPENDS ${_CHISEL_GLSL} ${_CHISEL_WGSL} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_shaders.cmake
    COMMENT "Embedding compute shaders -> gpu_shaders_generated.h"
    VERBATIM)
add_custom_target(chisel_shaders DEPENDS "${CHISEL_SHADERS_HEADER}")

# UI fonts (IBM Plex, OFL) for the modern skin, embedded the same way: one generated
# header of byte arrays, regenerated when a TTF changes. See cmake/embed_fonts.cmake.
set(CHISEL_FONTS_HEADER "${CHISEL_GENERATED_DIR}/ui_fonts_generated.h")
file(GLOB _CHISEL_FONTS CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts/*.ttf")
add_custom_command(
    OUTPUT "${CHISEL_FONTS_HEADER}"
    COMMAND ${CMAKE_COMMAND}
        -DFONT_DIR=${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts
        -DOUT=${CHISEL_FONTS_HEADER}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_fonts.cmake
    DEPENDS ${_CHISEL_FONTS} ${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_fonts.cmake
    COMMENT "Embedding UI fonts -> ui_fonts_generated.h"
    VERBATIM)
add_custom_target(chisel_fonts DEPENDS "${CHISEL_FONTS_HEADER}")

# ---------------------------------------------------------------------------
# Emscripten web target (Stage 9 bring-up). Cross-compiling with emcmake sets
# EMSCRIPTEN; this must come before the wgpu-native branch below. The web build
# has NO wgpu-native fetch and NO find_package(glfw3/OpenGL/X11) — the browser
# supplies WebGPU via --use-port=emdawnwebgpu (NOT the deprecated -sUSE_WEBGPU)
# and GLFW is emulated by -sUSE_GLFW=3. This block sets up the web-flavored deps
# (imgui) + the shared web flags, then FALLS THROUGH (no return) to the shared
# `chisel` target below, which is guarded backend/EMSCRIPTEN-conditional. The
# earlier probe target (chisel-wgpu-probe) proved the toolchain + async adapter
# pattern; the full app is the next milestone. See ../webgpu-emscripten-handoff.md.
# ---------------------------------------------------------------------------
if(EMSCRIPTEN)
    # Memory64: wasm64, the heap may pass 4 GB (Chrome/Edge/Firefox; no Safari/WebKit).
    # Every object must be built 64-bit, so it goes on globally, before any target.
    # build-web stays wasm32 and build-web64 turns this on; itch ships both and the
    # page picks one per browser (packaging/web/pack-itch.sh).
    option(CHISEL_WEB_MEMORY64 "Web: build wasm64 (heap past 4 GB, no Safari)" OFF)
    if(CHISEL_WEB_MEMORY64)
        add_compile_options(-sMEMORY64=1)
        add_link_options(-sMEMORY64=1)
    endif()
endif()
if(EMSCRIPTEN AND CHISEL_GPU_BACKEND STREQUAL "webgpu")
    # Web flags. The emdawnwebgpu port is needed at compile (headers) AND link;
    # -sUSE_GLFW=3 is a link-only setting (warns if passed at compile), so it's
    # applied to link_options alone below.
    set(CHISEL_WEB_FLAGS --use-port=emdawnwebgpu)

    # Dear ImGui for the web build: core + GLFW platform backend + WebGPU renderer.
    # Same source list as native webgpu, but do NOT define
    # IMGUI_IMPL_WEBGPU_BACKEND_WGPU — imgui_impl_wgpu.h auto-selects the DAWN /
    # emdawnwebgpu flavor under __EMSCRIPTEN__ (the wgpu-native flavor pulls in
    # <webgpu/wgpu.h>, which the web port doesn't ship).
    add_library(imgui_wgpu STATIC
        external/imgui/imgui.cpp
        external/imgui/imgui_draw.cpp
        external/imgui/imgui_tables.cpp
        external/imgui/imgui_widgets.cpp
        external/imgui/imgui_demo.cpp
        external/imgui/imgui_impl_glfw.cpp
        external/imgui/imgui_impl_wgpu.cpp
        external/imgui/ImGuiFileDialog.cpp)  # used by main.cpp; web save/load stubbed later
    target_include_directories(imgui_wgpu PUBLIC external/imgui)
    target_compile_options(imgui_wgpu PUBLIC ${CHISEL_WEB_FLAGS})

    message(STATUS "WebGPU backend (Emscripten): building full app 'chisel' for the browser")
    # no return() — fall through to the shared chisel target below.
endif()

# ---------------------------------------------------------------------------
# WebGPU backend (Stage 2 bring-up). Fetches the wgpu-native prebuilt and builds
# the bring-up probe targets. The full chisel app is NOT portable to webgpu until
# the gpu:: seam lands, so this backend currently builds only the probes; the GL
# build below is skipped entirely (return). Native dev impl = wgpu-native; the web
# build (Emscripten -sUSE_WEBGPU) is wired in a later stage. See ../webgpu-port-plan.md.
# ---------------------------------------------------------------------------
if(NOT EMSCRIPTEN AND CHISEL_GPU_BACKEND STREQUAL "webgpu")
    include(FetchContent)
    set(WGPU_NATIVE_VERSION "v29.0.1.1" CACHE STRING "wgpu-native release tag")
    set(_wgpu_base "https://github.com/gfx-rs/wgpu-native/releases/download/${WGPU_NATIVE_VERSION}")
    if(WIN32)
        set(_wgpu_url "${_wgpu_base}/wgpu-windows-x86_64-msvc-release.zip")
    elseif(APPLE)
        set(_wgpu_url "${_wgpu_base}/wgpu-macos-x86_64-release.zip")
    else()
        set(_wgpu_url "${_wgpu_base}/wgpu-linux-x86_64-release.zip")
    endif()
    message(STATUS "Fetching wgpu-native prebuilt: ${_wgpu_url}")
    FetchContent_Declare(wgpu_native URL "${_wgpu_url}")
    FetchContent_MakeAvailable(wgpu_native)

    add_library(wgpu SHARED IMPORTED GLOBAL)
    if(WIN32)
        # win/apple paths are best-effort (linux-only dev box here) — verified on Linux.
        set_target_properties(wgpu PROPERTIES
            IMPORTED_LOCATION "${wgpu_native_SOURCE_DIR}/lib/wgpu_native.dll"
            IMPORTED_IMPLIB   "${wgpu_native_SOURCE_DIR}/lib/wgpu_native.dll.lib"
            INTERFACE_INCLUDE_DIRECTORIES "${wgpu_native_SOURCE_DIR}/include")
    else()
        # The prebuilt .so ships without a SONAME; without this CMake records the
        # (relative) link-line path as DT_NEEDED and the loader can't find it from
        # another cwd. IMPORTED_NO_SONAME makes NEEDED the bare filename, resolved
        # via RUNPATH (BUILD_RPATH below).
        set_target_properties(wgpu PROPERTIES
            IMPORTED_LOCATION "${wgpu_native_SOURCE_DIR}/lib/libwgpu_native.so"
            IMPORTED_NO_SONAME TRUE
            INTERFACE_INCLUDE_DIRECTORIES "${wgpu_native_SOURCE_DIR}/include")
    endif()

    add_executable(chisel-wgpu-probe src/gpu/wgpu_probe.cpp)
    target_link_libraries(chisel-wgpu-probe PRIVATE wgpu)
    set_target_properties(chisel-wgpu-probe PROPERTIES BUILD_RPATH "${wgpu_native_SOURCE_DIR}/lib")

    # Stage 2 Step 2: on-screen cleared frame. Needs a windowing system (GLFW with
    # GLFW_NO_API) and, for the X11 surface source, the native X11 handles.
    find_package(glfw3 3.3 REQUIRED)

    # Dear ImGui for the webgpu build: core + GLFW platform backend + WebGPU
    # renderer backend. Do NOT glob external/imgui/*.cpp — that pulls in
    # imgui_impl_opengl3.cpp (needs a GL loader). List sources explicitly. The
    # WGPU renderer needs IMGUI_IMPL_WEBGPU_BACKEND_WGPU (the wgpu-native flavor;
    # it includes <webgpu/wgpu.h>, which the prebuilt ships alongside webgpu.h).
    add_library(imgui_wgpu STATIC
        external/imgui/imgui.cpp
        external/imgui/imgui_draw.cpp
        external/imgui/imgui_tables.cpp
        external/imgui/imgui_widgets.cpp
        external/imgui/imgui_demo.cpp
        external/imgui/imgui_impl_glfw.cpp
        external/imgui/imgui_impl_wgpu.cpp
        external/imgui/ImGuiFileDialog.cpp)  # used by the full app (main.cpp), not the probe
    target_include_directories(imgui_wgpu PUBLIC external/imgui)
    target_compile_definitions(imgui_wgpu PUBLIC IMGUI_IMPL_WEBGPU_BACKEND_WGPU)
    target_link_libraries(imgui_wgpu PUBLIC wgpu glfw)  # wgpu propagates the webgpu headers

    # Stage 3 mesh+camera: pull in the GL-free CPU sources from the reference tree
    # (icosphere generation, mesh normals/adjacency, camera math). None of these
    # touch OpenGL, so they compile clean into the webgpu probe.
    add_executable(chisel-wgpu-window
        src/gpu/wgpu_window.cpp
        src/gpu/webgpu_backend.cpp   # gpu:: seam (WebGPU backend, compute path)
        src/sphere.cpp
        src/mesh.cpp
        src/paint_layers.cpp
        src/camera.cpp)
    target_include_directories(chisel-wgpu-window PRIVATE include)
    # Canonical WGSL kernels are loaded from disk at runtime (no drift vs the .wgsl
    # reference files). Build-time embedding lands with the gpu:: seam; until then
    # the probe reads them from the source tree via this absolute path.
    # CHISEL_BACKEND_WEBGPU selects the gpu:: seam's WebGPU backend (gpu/gpu.h).
    target_compile_definitions(chisel-wgpu-window PRIVATE
        CHISEL_WGSL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders/wgsl"
        CHISEL_BACKEND_WEBGPU)
    target_link_libraries(chisel-wgpu-window PRIVATE wgpu glfw imgui_wgpu)
    set_target_properties(chisel-wgpu-window PROPERTIES BUILD_RPATH "${wgpu_native_SOURCE_DIR}/lib")
    if(UNIX AND NOT APPLE)
        find_package(X11 REQUIRED)
        target_link_libraries(chisel-wgpu-window PRIVATE ${X11_LIBRARIES})
    endif()

    message(STATUS "WebGPU backend: building full app 'chisel' + bring-up probes")
    # NOTE: no return() — the full chisel app is built below, backend-conditional.
elseif(NOT EMSCRIPTEN)
    # ---- GL-only deps (the WebGPU branch set up wgpu / imgui_wgpu / glfw above;
    #      the Emscripten branch set up its own web imgui / flags above) ----
    find_package(OpenGL REQUIRED)
    find_package(glfw3 3.3 REQUIRED)

    # Glad (OpenGL loader) - we'll generate a minimal one
    add_library(glad STATIC src/glad.c)
    target_include_directories(glad PUBLIC include)

    # Dear ImGui (vendored). Exclude imgui_impl_wgpu.cpp — that's the WebGPU renderer
    # backend (vendored for the webgpu build); it needs webgpu headers and must not be
    # compiled into the GL app, which uses imgui_impl_opengl3.cpp.
    file(GLOB IMGUI_SOURCES external/imgui/*.cpp)
    list(FILTER IMGUI_SOURCES EXCLUDE REGEX "imgui_impl_wgpu\\.cpp$")
    add_library(imgui STATIC ${IMGUI_SOURCES})
    target_include_directories(imgui PUBLIC external/imgui)
    target_link_libraries(imgui PRIVATE glfw)
endif()

# The gpu:: seam backend source is the only backend-specific app source: GL uses
# gl_backend.cpp + the glad loader lib; WebGPU uses webgpu_backend.cpp + wgpu.
if(CHISEL_GPU_BACKEND STREQUAL "webgpu")
    set(CHISEL_BACKEND_SRC src/gpu/webgpu_backend.cpp src/gpu/wgpu_surface.cpp)
else()
    set(CHISEL_BACKEND_SRC src/gpu/gl_backend.cpp)
endif()

# MikkTSpace (vendored, zlib): the tangent frames the normal-map bake writes against,
# the convention engines and DCCs rebuild from normals + UVs. Plain C, one file.
add_library(mikktspace STATIC external/mikktspace/mikktspace.c)
if(NOT MSVC)
    target_compile_options(mikktspace PRIVATE -w)
endif()

# Main executable
if(NOT WIN32 AND NOT EMSCRIPTEN)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -no-pie")
endif()
add_executable(chisel
    src/main.cpp
    src/mesh.cpp
    src/glb.cpp
    src/scene.cpp
    src/object_xform.cpp
    src/part_source.cpp
    src/seat.cpp
    src/kit_library.cpp
    src/kit_parts.cpp
    src/scene_snapshot.cpp
    src/twins.cpp
    src/insert_controller.cpp
    src/renderer.cpp
    src/camera.cpp
    src/input.cpp
    src/settings.cpp
    src/session_files.cpp
    src/sphere.cpp
    src/text_overlay.cpp
    src/brush.cpp
    src/undo.cpp
    src/multires_stack.cpp
    src/fold_repair.cpp
    src/multires_gpu.cpp
    src/remesh.cpp
    ${CHISEL_BACKEND_SRC}
    src/compute_common.cpp
    src/compute_draw.cpp
    src/compute_smooth.cpp
    src/compute_crease_pinch.cpp
    src/compute_move.cpp
    src/compute_limb.cpp
    src/compute_pose.cpp
    src/compute_lists.cpp
    src/pose.cpp
    src/clip.cpp
    src/web_bridge.cpp
    src/app_files.cpp
    src/file_browser.cpp
    src/app_ops.cpp
    src/quad_dyntopo.cpp
    src/tri_dyntopo.cpp
    src/untangle.cpp
    src/app_render.cpp
    src/app_idle.cpp
    src/retopo.cpp
    src/retopo_flow.cpp
    src/retopo_input.cpp
    src/uv_unwrap.cpp
    src/bake.cpp
    src/uv_export.cpp
    src/compute_mask.cpp
    src/compute_density.cpp
    src/compute_color.cpp
    src/paint_layers.cpp
    src/compute_alpha.cpp
    src/compute_remesh.cpp
    src/compute_multires.cpp
    src/compute_cascade.cpp
    src/brush_alpha.cpp
    src/sdf.cpp
    src/patch_layout.cpp
    src/patch_trace.cpp
    src/patch_local.cpp
    src/ui_overlay.cpp
    src/ui_skin.cpp
    src/ui_icons.cpp
    src/ui_backdrop.cpp
    src/debug_console.cpp
    src/bench.cpp
    src/project_file.cpp
    src/project_file_v1.cpp
    src/window_icon.cpp
    src/tablet.cpp
    src/recorder.cpp
)

target_include_directories(chisel PRIVATE include external ${CHISEL_GENERATED_DIR})
# Compute kernels run through the gpu:: seam. The seam selects backend handle types
# at compile time via this macro (see include/gpu/gpu.h). WebGPU also needs the WGSL
# kernel dir (loaded from disk at runtime, like the probe).
if(CHISEL_GPU_BACKEND STREQUAL "webgpu")
    # GLFW must not pull in GL/gl.h: glad.h is still included (via compute.h, for the
    # GL typedefs like GLuint) and errors if a real GL header preceded it. We never
    # call or link GL on this backend, so the typedefs are all we want from glad.
    target_compile_definitions(chisel PRIVATE CHISEL_BACKEND_WEBGPU
        GLFW_INCLUDE_NONE
        CHISEL_WGSL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders/wgsl")
else()
    target_compile_definitions(chisel PRIVATE CHISEL_BACKEND_GL)
endif()
add_dependencies(chisel chisel_shaders chisel_fonts)
target_link_libraries(chisel PRIVATE mikktspace)

# Patch layout's row counts run on the GPU only (layout_gpu.cpp). Until 2026-12-04 the vendored
# HiGHS solver (MILP) backed them up and picked the old graph layout's corners; removed then.

# W0 fiber probe (dev only, never built by default): a job on an emscripten fiber doing
# gpu:: readbacks between frames. `cmake --build build-web --target chisel-fiber-probe`.
if(EMSCRIPTEN)
    add_executable(chisel-fiber-probe EXCLUDE_FROM_ALL src/gpu/fiber_probe.cpp src/gpu/webgpu_backend.cpp)
    target_include_directories(chisel-fiber-probe PRIVATE ${CMAKE_SOURCE_DIR}/include)
    target_compile_definitions(chisel-fiber-probe PRIVATE CHISEL_BACKEND_WEBGPU=1)
    target_compile_options(chisel-fiber-probe PRIVATE ${CHISEL_WEB_FLAGS})
    target_link_options(chisel-fiber-probe PRIVATE ${CHISEL_WEB_FLAGS} -sASYNCIFY=1
        -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=4GB)
    set_target_properties(chisel-fiber-probe PROPERTIES SUFFIX ".html")
endif()

# Emscripten web build: emdawnwebgpu port + emulated GLFW (compile+link), ASYNCIFY
# for the event-loop-yielding async readbacks, memory growth, and an .html shell.
# NOTE: JSPI (-sJSPI) was tried 2026-07-02 — near-zero overhead, but it can only
# suspend on a WebAssembly.promising stack. Startup polls (inside main()) work, but
# the RAF main-loop callback is NOT promising, so any in-frame readback throws
# "SuspendError: trying to suspend without WebAssembly.promising". JSPI is viable
# only once NO readback happens inside the frame (see wgpu-finishline.md item 2).
if(EMSCRIPTEN)
    target_compile_options(chisel PRIVATE ${CHISEL_WEB_FLAGS})
    target_link_options(chisel PRIVATE
        ${CHISEL_WEB_FLAGS}
        -sUSE_GLFW=3
        -sASYNCIFY=1
        -sALLOW_MEMORY_GROWTH=1
        # 4 GB, the wasm32 ceiling (the default stops at 2 GB). A level-down on a
        # ~30M-tri model aborted the page at 2 GB (2026-11-17); the projection's own
        # peak is now ~1 GB there, but a cold descent also builds the upper levels'
        # topology and frames, which stay. app_ops refuses what still won't fit.
        # wasm64: 16 GB, Chrome's Memory64 ceiling; app_ops still refuses what won't fit.
        $<IF:$<BOOL:${CHISEL_WEB_MEMORY64}>,-sMAXIMUM_MEMORY=16GB,-sMAXIMUM_MEMORY=4GB>
        # ccall backs the file-picker JS→C callback (chisel_web_import_done);
        # stringToNewUTF8 hands the stored settings blob back out of localStorage
        # (settings.cpp). Without the export they get DCE'd out of the runtime.
        -sEXPORTED_RUNTIME_METHODS=ccall,stringToNewUTF8
        # Custom full-window shell: canvas is 100vw x 100vh (no logo/spinner/textarea,
        # no stock "Resize canvas" button). The app reads clientWidth/clientHeight and
        # sizes the surface/depth to match, so attachments never diverge (see main.cpp).
        --shell-file ${CMAKE_SOURCE_DIR}/packaging/web/shell.html)
    set_target_properties(chisel PROPERTIES SUFFIX ".html"
        LINK_DEPENDS ${CMAKE_SOURCE_DIR}/packaging/web/shell.html)
    # Harden the emitted WebGPU glue against the late map-abort rejection wiping a
    # reused buffer's bufferOnUnmaps entry (frame-killing TypeError on itch) — see
    # cmake/patch_webgpu_glue.py for the full story.
    add_custom_command(TARGET chisel POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E env python3
            ${CMAKE_SOURCE_DIR}/cmake/patch_webgpu_glue.py
            $<TARGET_FILE_DIR:chisel>/chisel.js
        COMMENT "Patching WebGPU glue (bufferOnUnmaps hardening)")
endif()

# Version: an explicit -DCHISEL_VERSION (CI injects the tag) wins; otherwise
# derive from git; "dev" only as a last resort for a tagless local tree.
if(NOT CHISEL_VERSION)
    execute_process(
        COMMAND git describe --tags --always
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE CHISEL_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
endif()
if(NOT CHISEL_VERSION)
    set(CHISEL_VERSION "dev")
endif()
message(STATUS "Chisel version: ${CHISEL_VERSION}")
target_compile_definitions(chisel PRIVATE CHISEL_VERSION="${CHISEL_VERSION}")

if(EMSCRIPTEN)
    # WebGPU + GLFW come from the emdawnwebgpu port / -sUSE_GLFW=3 (no link targets).
    target_link_libraries(chisel PRIVATE imgui_wgpu)
elseif(CHISEL_GPU_BACKEND STREQUAL "webgpu")
    target_link_libraries(chisel PRIVATE wgpu glfw imgui_wgpu)
    # The prebuilt .so ships without a SONAME (see wgpu IMPORTED_NO_SONAME above);
    # RUNPATH lets the loader find it from any cwd.
    set_target_properties(chisel PROPERTIES BUILD_RPATH "${wgpu_native_SOURCE_DIR}/lib")
    # Windows has no RPATH: the loader looks next to the exe, so put the DLL there.
    if(WIN32)
        foreach(_t chisel chisel-wgpu-probe chisel-wgpu-window)
            add_custom_command(TARGET ${_t} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${wgpu_native_SOURCE_DIR}/lib/wgpu_native.dll" "$<TARGET_FILE_DIR:${_t}>")
        endforeach()
    endif()
else()
    target_link_libraries(chisel PRIVATE glad OpenGL::GL glfw imgui)
endif()
if(MSVC)
    target_compile_definitions(chisel PRIVATE _USE_MATH_DEFINES)
endif()
if(NOT WIN32 AND NOT EMSCRIPTEN)
    target_link_libraries(chisel PRIVATE m dl)
endif()
# Session recorder (src/recorder.cpp, File > Record in special projects): the linker sends every GLFW input
# call and fopen/rename/remove through it, so it sees all input and a replay can hand the same back and block
# writes. GNU ld's --wrap: native Linux only (MSVC has no such switch; the browser has its own GLFW).
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    target_compile_definitions(chisel PRIVATE CHISEL_RECORDER)
    set(CHISEL_REC_WRAP glfwPollEvents glfwWaitEvents glfwWaitEventsTimeout glfwGetTime glfwGetKey
        glfwGetMouseButton glfwGetCursorPos glfwSetCursorPos glfwGetWindowAttrib glfwSetCursorPosCallback
        glfwSetMouseButtonCallback glfwSetScrollCallback glfwSetKeyCallback glfwSetCharCallback
        glfwSetCursorEnterCallback glfwSetWindowFocusCallback glfwSetDropCallback fopen rename remove)
    foreach(fn ${CHISEL_REC_WRAP})
        target_link_options(chisel PRIVATE "LINKER:--wrap=${fn}")
    endforeach()
endif()
# The autosave writer (session_files.cpp) runs on a std::thread. Native only: the web
# build skips autosave entirely and links no thread runtime.
if(NOT EMSCRIPTEN)
    find_package(Threads REQUIRED)
    target_link_libraries(chisel PRIVATE Threads::Threads)
endif()

# Pen tablet (src/tablet.cpp): direct Xlib calls need libX11. XInput2 (libXi) is
# dlopen'd at runtime and its headers are vendored under external/xinput2, so
# libxi-dev is NOT a build dependency — only the ubiquitous libX11 dev headers.
# No X11 on the web build (the browser supplies input via GLFW emulation).
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    find_package(X11 REQUIRED)
    target_link_libraries(chisel PRIVATE ${X11_LIBRARIES})
    target_include_directories(chisel PRIVATE external/xinput2)

    # Native-Wayland pen (tablet.cpp): GLFW binds no tablet protocol and KWin 6.7 no
    # longer turns pen input into pointer input, so Chisel binds zwp_tablet_v2 itself.
    # Pointer warp: edge-wrapped drags, since GLFW can't move the pointer on Wayland.
    # The protocol glue under external/wayland-tablet is pre-generated by wayland-scanner
    # (no scanner or wayland-protocols needed at build time), ON PURPOSE with the old
    # 1.18 scanner: newer scanners emit wl_proxy_marshal_flags, which needs libwayland
    # 1.20 to build and to run, and the AppImage is built on 1.18. The old calls exist
    # in every libwayland. The .xml sources sit beside the glue. Optional: without
    # wayland-client/-cursor, or with GLFW < 3.4, it compiles out and the pen still
    # works through XWayland.
    find_package(PkgConfig QUIET)
    if(PKG_CONFIG_FOUND)
        pkg_check_modules(WAYLAND_TABLET QUIET wayland-client wayland-cursor)
    endif()
    if(WAYLAND_TABLET_FOUND)
        target_sources(chisel PRIVATE external/wayland-tablet/tablet-unstable-v2-protocol.c
                                      external/wayland-tablet/pointer-warp-v1-protocol.c)
        target_include_directories(chisel PRIVATE external/wayland-tablet ${WAYLAND_TABLET_INCLUDE_DIRS})
        target_link_libraries(chisel PRIVATE ${WAYLAND_TABLET_LIBRARIES})
        target_compile_definitions(chisel PRIVATE CHISEL_WAYLAND_TABLET)
    endif()
endif()

# Windows pen tablet (src/tablet.cpp): WinTab headers are vendored under
# external/wintab and Wintab32.dll is LoadLibrary'd at runtime, so there is no
# build/link dependency (user32/gdi32 for the message window are default).
if(WIN32)
    target_include_directories(chisel PRIVATE external/wintab)
endif()

# GPU seam — GL backend test (Seam Step 2a). Headless GL 4.3 compute check that the
# gpu:: seam's GL backend reproduces the mask kernel (CPU-referenced). GL-only (links
# glad/OpenGL); skipped under the webgpu config.
if(CHISEL_GPU_BACKEND STREQUAL "gl")
    add_executable(chisel-gl-compute-test
        src/gpu/gl_compute_test.cpp
        src/gpu/gl_backend.cpp
        src/sphere.cpp
        src/mesh.cpp
        src/paint_layers.cpp)
    target_include_directories(chisel-gl-compute-test PRIVATE include)
    target_compile_definitions(chisel-gl-compute-test PRIVATE
        CHISEL_BACKEND_GL
        CHISEL_GLSL_DIR="${CMAKE_CURRENT_SOURCE_DIR}/shaders/glsl")
    target_link_libraries(chisel-gl-compute-test PRIVATE glad OpenGL::GL glfw)
    if(UNIX AND NOT WIN32)
        target_link_libraries(chisel-gl-compute-test PRIVATE m dl)
    endif()
endif()

# chisel-layout: headless dev tool, patch layout on an OBJ (traced, or an exported graph checked against the Python
# prototype, flowshading/m3-highs/). Row counts / cross field / loop searches / relax on the GPU (layout_gpu.cpp)
# through the GL backend in a hidden window. On a native webgpu tree the same tool runs them through wgpu-native on a
# headless device (step W1 of the web layout: WebGPU-only problems show up here, where they're easy to debug).
if(CHISEL_GPU_BACKEND STREQUAL "webgpu" AND NOT EMSCRIPTEN)
    add_executable(chisel-layout src/patch_layout_tool.cpp src/patch_layout.cpp src/patch_trace.cpp src/patch_local.cpp
                   src/layout_gpu.cpp src/gpu/webgpu_backend.cpp)
    target_include_directories(chisel-layout PRIVATE include ${CHISEL_GENERATED_DIR})
    find_package(Threads REQUIRED)
    target_compile_definitions(chisel-layout PRIVATE CHISEL_BACKEND_WEBGPU CHISEL_LAYOUT_GPU=1)
    target_link_libraries(chisel-layout PRIVATE Threads::Threads wgpu)
    set_target_properties(chisel-layout PROPERTIES BUILD_RPATH "${wgpu_native_SOURCE_DIR}/lib")
    add_dependencies(chisel-layout chisel_shaders)
endif()
if(CHISEL_GPU_BACKEND STREQUAL "gl" AND NOT EMSCRIPTEN)
    add_executable(chisel-layout src/patch_layout_tool.cpp src/patch_layout.cpp src/patch_trace.cpp src/patch_local.cpp)
    target_include_directories(chisel-layout PRIVATE include)
    find_package(Threads REQUIRED)
    target_link_libraries(chisel-layout PRIVATE Threads::Threads)
    target_sources(chisel-layout PRIVATE src/layout_gpu.cpp src/gpu/gl_backend.cpp)
    target_include_directories(chisel-layout PRIVATE ${CHISEL_GENERATED_DIR})
    target_compile_definitions(chisel-layout PRIVATE CHISEL_BACKEND_GL CHISEL_LAYOUT_GPU=1)
    target_link_libraries(chisel-layout PRIVATE glad OpenGL::GL glfw)
    if(UNIX AND NOT WIN32)
        target_link_libraries(chisel-layout PRIVATE m dl)
    endif()
    add_dependencies(chisel-layout chisel_shaders)
endif()
# The app's Patch layout (special project) runs the same GPU stages on its own thread, in a hidden window's
# context (layout_gpu::app_begin). Native GL: the native WebGPU backend's batching is one thread's.
if(CHISEL_GPU_BACKEND STREQUAL "gl" AND NOT EMSCRIPTEN)
    target_sources(chisel PRIVATE src/layout_gpu.cpp)
    target_compile_definitions(chisel PRIVATE CHISEL_LAYOUT_GPU_APP=1)
endif()
# The web runs them on the app's own WebGPU device, from a fiber a slice per frame (sdf.cpp web_layout_*).
if(EMSCRIPTEN)
    target_sources(chisel PRIVATE src/layout_gpu.cpp)
    target_compile_definitions(chisel PRIVATE CHISEL_LAYOUT_GPU_WEB=1)
endif()

option(CHISEL_DEBUG_MULTIRES "Run post-projection cascade-to-L_max truth check" OFF)
if(CHISEL_DEBUG_MULTIRES)
    target_compile_definitions(chisel PRIVATE CHISEL_DEBUG_MULTIRES)
endif()

option(CHISEL_DEBUG_REMESH "Trace where the remesher introduces topology defects" OFF)
if(CHISEL_DEBUG_REMESH)
    target_compile_definitions(chisel PRIVATE CHISEL_DEBUG_REMESH)
endif()

option(CHISEL_DEBUG "Enable Chisel debug asserts + synchronous GL debug output" OFF)
if(CHISEL_DEBUG)
    target_compile_definitions(chisel PRIVATE CHISEL_DEBUG)
endif()

# Copy assets next to the executable (works for both single- and multi-config generators)
if(EXISTS ${CMAKE_SOURCE_DIR}/assets)
    file(COPY assets DESTINATION ${CMAKE_BINARY_DIR})
    add_custom_command(TARGET chisel POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_SOURCE_DIR}/assets $<TARGET_FILE_DIR:chisel>/assets
    )
endif()
