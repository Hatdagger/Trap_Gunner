# Trap Gunner on Android (and the desktop GLES test build).
#
# Same rule as tg_framework_overlay.cmake: the psxrecomp and recomp-ui
# submodules are never edited. Android needs three kinds of change, all made
# here at configure time:
#
#   1. runtime.cmake itself: the game becomes a shared library (libmain.so,
#      loaded by SDL's Java activity) instead of an executable, SDL3 is built
#      as libSDL3.so beside it, and GLES/EGL replace desktop OpenGL.
#      -> tg_android_runtime_cmake() writes a patched copy to include.
#   2. Sources: the AArch64 fiber replaces the ucontext one (bionic has no
#      ucontext), main() is wrapped by android/src/tg_android_main.c, and the
#      launcher's GL context becomes OpenGL ES.
#   3. The desktop-GL 3.3 renderer runs on ES 3 through android/src/
#      tg_gles_compat.{h,c}, force-included into gpu_gl_renderer.c.
#
# -DTG_GLES_DESKTOP_TEST=ON applies (2)'s launcher change and (3) to a normal
# desktop build, so the GLES path can be exercised on Mesa without a phone.

option(TG_GLES_DESKTOP_TEST
    "Desktop build that renders through the Android GLES path (Mesa testing)" OFF)
set(TG_GLES OFF)
if(ANDROID OR TG_GLES_DESKTOP_TEST)
    set(TG_GLES ON)
endif()
set(TG_ANDROID_SRC "${CMAKE_CURRENT_LIST_DIR}/../android/src")
get_filename_component(TG_ANDROID_SRC "${TG_ANDROID_SRC}" ABSOLUTE)
set(TG_ANDROID_OVERLAY_DIR "${CMAKE_BINARY_DIR}/tg_android")

# ---- 1. runtime.cmake -------------------------------------------------------

# Sets <out_var> to the runtime.cmake to include: the framework's own on
# desktop, a patched copy on Android.
function(tg_android_runtime_cmake out_var)
    set(_orig "${PSXRECOMP_ROOT}/runtime/runtime.cmake")
    if(NOT ANDROID)
        set(${out_var} "${_orig}" PARENT_SCOPE)
        return()
    endif()
    set(TG_OVERLAY_CURRENT "${_orig}")
    file(READ "${_orig}" _c)
    string(REPLACE "\r\n" "\n" _c "${_c}")
    # The copy lives in the build tree; keep its includes pointing home.
    string(REPLACE "\${CMAKE_CURRENT_LIST_DIR}" "${PSXRECOMP_ROOT}/runtime" _c "${_c}")

    # The game is a library SDLActivity loads, not an executable.
    _tg_replace(_c "    add_executable(\${target}
        \${PSXRECOMP_RUNTIME_SOURCES}"
"    add_library(\${target} SHARED
        \${PSXRECOMP_RUNTIME_SOURCES}")

    # SDL3 as libSDL3.so: its Java glue registers natives against it.
    _tg_replace(_c [=[set(SDL_SHARED OFF CACHE BOOL "Build SDL3 shared library" FORCE)]=]
                   [=[set(SDL_SHARED ON CACHE BOOL "Build SDL3 shared library" FORCE)]=])
    _tg_replace(_c [=[set(SDL_STATIC ON CACHE BOOL "Build SDL3 static library" FORCE)]=]
                   [=[set(SDL_STATIC OFF CACHE BOOL "Build SDL3 static library" FORCE)]=])

    # No desktop OpenGL on Android: link GLES 3 + EGL instead.
    _tg_replace(_c "        if(COMMAND recomp_resolve_gl)
            recomp_resolve_gl(_psx_gl_target)"
"        if(ANDROID)
            set(_psx_gl_target GLESv3 EGL android log)
            target_link_libraries(\${target} PRIVATE \${_psx_gl_target})
        elseif(COMMAND recomp_resolve_gl)
            recomp_resolve_gl(_psx_gl_target)")

    set(_out "${TG_ANDROID_OVERLAY_DIR}/runtime.cmake")
    file(WRITE "${_out}.tmp" "${_c}")
    file(COPY_FILE "${_out}.tmp" "${_out}" ONLY_IF_DIFFERENT)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_orig}")
    set(${out_var} "${_out}" PARENT_SCOPE)
endfunction()

# ---- helpers ----------------------------------------------------------------

# The current source of <target> whose path ends in <suffix> (after any
# earlier overlay swapped it).
function(_tg_android_find_source target suffix out_var)
    get_target_property(_srcs ${target} SOURCES)
    set(_hit "")
    foreach(_s IN LISTS _srcs)
        string(LENGTH "${_s}" _l)
        string(LENGTH "${suffix}" _sl)
        if(_l GREATER_EQUAL _sl)
            math(EXPR _o "${_l} - ${_sl}")
            string(SUBSTRING "${_s}" ${_o} -1 _tail)
            if(_tail STREQUAL "${suffix}")
                set(_hit "${_s}")
                break()
            endif()
        endif()
    endforeach()
    if(_hit STREQUAL "")
        message(FATAL_ERROR "tg android: no source ending in ${suffix} in ${target}")
    endif()
    set(${out_var} "${_hit}" PARENT_SCOPE)
endfunction()

# Replace source <current> of <target> with <replacement>; <home> is the
# directory whose quoted includes the replacement still needs.
function(_tg_android_swap target current replacement home)
    get_target_property(_srcs ${target} SOURCES)
    list(FIND _srcs "${current}" _idx)
    if(_idx EQUAL -1)
        message(FATAL_ERROR "tg android: ${current} is not a source of ${target}")
    endif()
    list(REMOVE_AT _srcs ${_idx})
    list(INSERT _srcs ${_idx} "${replacement}")
    set_property(TARGET ${target} PROPERTY SOURCES ${_srcs})
    get_source_file_property(_inc "${current}" INCLUDE_DIRECTORIES)
    if(NOT _inc)
        set(_inc "")
    endif()
    set_source_files_properties("${replacement}" PROPERTIES
        INCLUDE_DIRECTORIES "${home};${_inc};${TG_ANDROID_SRC};${CMAKE_SOURCE_DIR}/ui")
endfunction()

# Read <path> into <var> (LF line ends) for anchored edits.
macro(_tg_android_read path var)
    set(TG_OVERLAY_CURRENT "${path}")
    file(READ "${path}" ${var})
    string(REPLACE "\r\n" "\n" ${var} "${${var}}")
endmacro()

function(_tg_android_write name content out_var)
    set(_out "${TG_ANDROID_OVERLAY_DIR}/${name}")
    file(WRITE "${_out}.tmp" "${content}")
    file(COPY_FILE "${_out}.tmp" "${_out}" ONLY_IF_DIFFERENT)
    set(${out_var} "${_out}" PARENT_SCOPE)
endfunction()

# ---- 2 + 3. sources -----------------------------------------------------------

function(tg_android_apply target)
    if(NOT TG_GLES)
        return()
    endif()
    target_compile_definitions(${target} PRIVATE TG_GLES=1)
    target_sources(${target} PRIVATE
        "${TG_ANDROID_SRC}/tg_gles_compat.c"
        "${TG_ANDROID_SRC}/tg_touch_pad.c")
    set_source_files_properties(
        "${TG_ANDROID_SRC}/tg_gles_compat.c"
        "${TG_ANDROID_SRC}/tg_touch_pad.c"
        PROPERTIES INCLUDE_DIRECTORIES "${TG_ANDROID_SRC}")

    # -- the renderer: GLES through the compat layer (no text edits) --------
    _tg_android_find_source(${target} "/gpu_gl_renderer.c" _gl)
    set_property(SOURCE "${_gl}" APPEND PROPERTY COMPILE_DEFINITIONS TG_GLES_REDIRECT=1)
    set_property(SOURCE "${_gl}" APPEND PROPERTY COMPILE_OPTIONS
        "-include" "${TG_ANDROID_SRC}/tg_gles_compat.h")
    set_property(SOURCE "${_gl}" APPEND PROPERTY INCLUDE_DIRECTORIES "${TG_ANDROID_SRC}")

    # -- main.cpp: ES context attributes (+ Android entry wrapper) ----------
    _tg_android_find_source(${target} "/main.cpp" _main)
    _tg_android_read("${_main}" _c)
    _tg_insert(_c "static void configure_core_gl_context_attributes() {
" "    /* Trap Gunner GLES (cmake/tg_android.cmake): OpenGL ES 3 context. */
    tg_gles_set_context_attributes();
    if (1) return;
" AFTER)
    _tg_insert(_c "static void configure_core_gl_context_attributes() {"
"#include \"tg_gles_compat.h\"
" BEFORE)
    if(ANDROID)
        # android/src/tg_android_main.c owns main(): it prepares the app's
        # storage, then calls the runtime's main under this name.
        _tg_replace(_c "int main(int argc, char** argv) {"
                       "extern \"C\" int tg_runtime_main(int argc, char** argv) {")
    endif()
    if(ANDROID)
        # Player 1 follows the controller actually in use. The runtime binds
        # P1 to the FIRST controller Android lists, and Android tablets often
        # list a built-in input device as a game controller ahead of the
        # real pad (the launcher reads every pad, so menus still worked).
        _tg_insert(_c "static PadSources pad_sources_for(const PlayerInput& p, bool dev_here) {"
[=[/* Trap Gunner Android (cmake/tg_android.cmake): player 1 follows the pad in
 * use. A button press (or a stick pushed well past centre) on any controller
 * that no other seat holds moves player 1 onto it. Only while no other local
 * seat is set to a controller, so local two-player routing is untouched. */
static void tg_android_follow_active_pad(PlayerInput& p) {
    for (int o = 1; o < PSX_MAX_PLAYERS; ++o)
        if (g_players[o].kind == 2) return;
    static bool listed = false;
    const int n = SDL_NumJoysticks();
    if (!listed) {
        listed = true;
        for (int i = 0; i < n; i++) {
            const char* jn = SDL_GetJoystickNameForID(SDL_JoystickGetDeviceInstanceID(i));
            std::fprintf(stdout, "tg_android: input device %d: %s%s\n", i,
                         jn ? jn : "(unnamed)",
                         SDL_IsGameController(i) ? " [game controller]" : "");
        }
    }
    for (int i = 0; i < n; i++) {
        if (!SDL_IsGameController(i)) continue;
        const SDL_JoystickID inst = SDL_JoystickGetDeviceInstanceID(i);
        if (p.handle && inst == p.instance) continue;
        if (device_claimed_by_other(0, inst)) continue;
        SDL_GameController* h = SDL_GameControllerFromInstanceID(inst);
        if (!h) h = SDL_GameControllerOpen(i);
        if (!h) continue;
        bool active = false;
        for (int b = 0; b < SDL_CONTROLLER_BUTTON_MAX && !active; b++)
            if (SDL_GameControllerGetButton(h, (SDL_GameControllerButton)b)) active = true;
        if (!active) {
            const int lx = SDL_GameControllerGetAxis(h, SDL_CONTROLLER_AXIS_LEFTX);
            const int ly = SDL_GameControllerGetAxis(h, SDL_CONTROLLER_AXIS_LEFTY);
            if (lx > 20000 || lx < -20000 || ly > 20000 || ly < -20000) active = true;
        }
        if (!active) continue;
        p.handle = h;
        p.instance = inst;
        p.preferred_instance = inst;
        SDL_JoystickGUID g = SDL_JoystickGetDeviceGUID(i);
        SDL_JoystickGetGUIDString(g, p.guid, (int)sizeof(p.guid));
        const char* name = SDL_GameControllerName(h);
        p.steering_wheel = psx_controller_name_is_wheel(name);
        p.rumble_known = false;
        p.rumble_warned = false;
        std::fprintf(stdout, "tg_android: player 1 now on controller (instance %d): %s\n",
                     (int)inst, name ? name : "(unnamed)");
        return;
    }
}

]=] BEFORE)
        _tg_insert(_c "    PlayerInput& p = g_players[s];
    const int  player  = s + 1;             /* keybinds.ini section (1..5) */
    /* Opt-in dev merge: P1 is driven by the keyboard AND every connected"
"    if (s == 0 && g_players[0].kind == 2)
        tg_android_follow_active_pad(g_players[0]);   /* Trap Gunner Android */
" BEFORE)
    endif()
    get_filename_component(_home "${PSXRECOMP_ROOT}/runtime/src/main.cpp" DIRECTORY)
    _tg_android_write("main.cpp" "${_c}" _main_out)
    _tg_android_swap(${target} "${_main}" "${_main_out}" "${_home}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_main}")

    # -- launcher (recomp-ui, SDL3 platform): ES context ---------------------
    if(RECOMP_UI_ROOT AND EXISTS "${RECOMP_UI_ROOT}/src/common/launcher_platform_sdl3.c")
        _tg_android_find_source(${target} "/launcher_platform_sdl3.c" _lp)
        _tg_android_read("${_lp}" _c)
        _tg_replace(_c "    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);"
"    /* Trap Gunner GLES (cmake/tg_android.cmake): OpenGL ES 3 context. */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);")
        if(ANDROID)
            # Keep SDL up between the launcher and the game: a full
            # SDL_Quit + SDL_Init inside one Android activity is fragile.
            _tg_replace(_c "    s_quit_sdl = quit_sdl;" "    s_quit_sdl = false; (void)quit_sdl;")
            _tg_replace(_c "static bool s_quit_sdl = true;" "static bool s_quit_sdl = false;")
        endif()
        get_filename_component(_home "${RECOMP_UI_ROOT}/src/common/launcher_platform_sdl3.c" DIRECTORY)
        _tg_android_write("launcher_platform_sdl3.c" "${_c}" _lp_out)
        _tg_android_swap(${target} "${_lp}" "${_lp_out}" "${_home}")

        # ImGui's GL backend in its ES 3 dialect (VAOs, like desktop). The
        # launcher's own GL code keeps its ES 2 subset (LNG_GLES2).
        get_target_property(_defs ${target} COMPILE_DEFINITIONS)
        if(_defs)
            list(REMOVE_ITEM _defs "IMGUI_IMPL_OPENGL_ES2=1")
            set_property(TARGET ${target} PROPERTY COMPILE_DEFINITIONS ${_defs})
        endif()
        target_compile_definitions(${target} PRIVATE IMGUI_IMPL_OPENGL_ES3=1 LNG_GLES2=1)
        if(NOT ANDROID)
            find_library(TG_GLESV2_LIBRARY GLESv2 REQUIRED)
            target_link_libraries(${target} PRIVATE "${TG_GLESV2_LIBRARY}")
        endif()
    endif()

    if(NOT ANDROID)
        return()
    endif()

    # -- Android only -----------------------------------------------------------
    # recomp-ui leaves its fonts/images unstaged on Android (it expects them
    # inside the APK); this port reads them from the app's files folder like
    # a PC build, so stage them the desktop way (they go into payload.zip).
    if(RECOMP_UI_ROOT AND EXISTS "${RECOMP_UI_ROOT}/cmake/recomp_ui_assets.cmake")
        # Its console tables are set when it is included, in the including
        # scope (recomp-ui includes it inside a function), so include it here.
        set(RUI_ASSETS "${RECOMP_UI_ROOT}/assets")
        include("${RECOMP_UI_ROOT}/cmake/recomp_ui_assets.cmake")
        _recomp_ui_stage_assets(${target} "psx")
    else()
        message(FATAL_ERROR "tg android: recomp-ui asset staging not available")
    endif()
    # recomp-ui's Android branch still uses the SDL2 name of this call.
    if(RECOMP_UI_ROOT)
        _tg_android_find_source(${target} "/launcher_imgui.cpp" _li)
        _tg_android_read("${_li}" _c)
        _tg_replace(_c "const char* base = SDL_AndroidGetInternalStoragePath();"
                       "const char* base = SDL_GetAndroidInternalStoragePath();")
        get_filename_component(_home "${RECOMP_UI_ROOT}/src/common/backends/imgui/launcher_imgui.cpp" DIRECTORY)
        _tg_android_write("launcher_imgui.cpp" "${_c}" _li_out)
        _tg_android_swap(${target} "${_li}" "${_li_out}" "${_home}")
    endif()
    # Relaunch (after mod changes etc.) re-execs /proc/self/exe on Linux,
    # which on Android is the system's app_process. tg_android_main.c has
    # the Android version (restart the app through the activity).
    _tg_android_find_source(${target} "/host_overlay.c" _ho)
    _tg_android_read("${_ho}" _c)
    _tg_replace(_c "#include <mach-o/dyld.h>
#endif
void psx_relaunch_self(int argc, char** argv) {"
"#include <mach-o/dyld.h>
#endif
void psx_relaunch_self_desktop_unused(int argc, char** argv);
void psx_relaunch_self_desktop_unused(int argc, char** argv) {")
    _tg_android_write("host_overlay.c" "${_c}" _ho_out)
    _tg_android_swap(${target} "${_ho}" "${_ho_out}" "${PSXRECOMP_ROOT}/runtime/src")

    _tg_android_find_source(${target} "/psx_fiber.c" _fiber)
    _tg_android_swap(${target} "${_fiber}" "${TG_ANDROID_SRC}/psx_fiber_aarch64.c"
                     "${PSXRECOMP_ROOT}/runtime/src")
    target_sources(${target} PRIVATE "${TG_ANDROID_SRC}/tg_android_main.c")
    set_source_files_properties("${TG_ANDROID_SRC}/tg_android_main.c"
        PROPERTIES INCLUDE_DIRECTORIES "${TG_ANDROID_SRC};${PSXRECOMP_ROOT}/runtime/include")
    # SDL finds main() with dlsym; keep it (and JNI hooks) visible.
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "main" PREFIX "lib" SUFFIX ".so"
        C_VISIBILITY_PRESET default CXX_VISIBILITY_PRESET default)
    target_link_options(${target} PRIVATE "-Wl,--no-undefined" "-Wl,-z,max-page-size=16384")
    # Bionic's FORTIFY turns some valid desktop idioms into hard errors (e.g.
    # realpath() into a buffer it cannot prove is PATH_MAX long, in the
    # framework's overlay-compiler host code). The desktop builds do not use
    # FORTIFY either.
    target_compile_options(${target} PRIVATE "-U_FORTIFY_SOURCE" "-D_FORTIFY_SOURCE=0")
endfunction()
