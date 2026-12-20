# Loaded by forge.cmake only for a full configuration, after forge::std.

function(_forge_define_tristate_option option_name default_value description)
    set(effective_value "${default_value}")
    if(DEFINED ${option_name})
        set(effective_value "${${option_name}}")
    endif()
    if(NOT effective_value STREQUAL "ON"
            AND NOT effective_value STREQUAL "OFF"
            AND NOT effective_value STREQUAL "AUTO")
        message(FATAL_ERROR "${option_name} must be one of ON, OFF, or AUTO")
    endif()
    # A directory-local override must not change the shared cache default.
    set(${option_name} "${default_value}" CACHE STRING "${description}")
    set_property(CACHE ${option_name} PROPERTY STRINGS ON OFF AUTO)
endfunction()

option(FORGE_ENABLE_FORGE_RUNTIME "Enable forge:: runtime utility targets" ON)
option(FORGE_ENABLE_FORGE_RESOURCE_POLICY "Enable forge:: resource policy facilities" ON)
_forge_define_tristate_option(FORGE_ENABLE_FORGE_IO AUTO "Enable forge:: IO backends when available")
_forge_define_tristate_option(FORGE_ENABLE_FORGE_IO_URING AUTO "Enable the Linux io_uring backend when available")

# Repeat the declarations on matching inclusions, but keep the existing
# probes and target configuration.
if(_forge_already_configured)
    return()
endif()

include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeDependencies.cmake")
_forge_compute_probe_fingerprint(
    _forge_runtime_probe_fingerprint "${CMAKE_CXX_STANDARD}"
    "${CMAKE_CURRENT_LIST_DIR}/probes/ForgeProbeDependencies.cmake")
_forge_refresh_probe_cache(
    FORGE_RUNTIME_PROBE_FINGERPRINT "${_forge_runtime_probe_fingerprint}" WITH_DEPENDENCIES
    FORGE_PROBE_LINUX_EPOLL_EVENTFD
    FORGE_PROBE_LINUX_IO_URING
    FORGE_PROBE_WINDOWS_IOCP
    FORGE_PROBE_MACOS_KQUEUE)

_forge_probe_compile("
    #include <sys/epoll.h>
    #include <sys/eventfd.h>
    #include <unistd.h>
    int main() {
        int ep = epoll_create1(EPOLL_CLOEXEC);
        int ev = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (ep >= 0) close(ep);
        if (ev >= 0) close(ev);
        return 0;
    }
" FORGE_PROBE_LINUX_EPOLL_EVENTFD)

_forge_probe_compile("
    #ifndef _WIN32
    #error Windows only
    #endif
    #ifndef NOMINMAX
    #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
    #endif
    #include <windows.h>
    int main() {
        HANDLE port = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
        if (port) CloseHandle(port);
        return port ? 0 : 1;
    }
" FORGE_PROBE_WINDOWS_IOCP)

# Check the target SDK, including every requested architecture. A universal
# target cannot have a different forge::io API in each slice. Without
# platform forwarding try_compile could check the host SDK or default CPU.
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin" AND NOT FORGE_ENABLE_FORGE_IO STREQUAL "OFF"
        AND NOT CMAKE_TRY_COMPILE_NO_PLATFORM_VARIABLES)
    include("${CMAKE_CURRENT_LIST_DIR}/probes/ForgeNativeChecks.cmake")
    function(_forge_probe_macos_kqueue)
        set(CMAKE_TRY_COMPILE_OSX_ARCHITECTURES "${CMAKE_OSX_ARCHITECTURES}")
        _forge_check_native_program([=[
            #include <TargetConditionals.h>
            #include <AvailabilityMacros.h>
            #include <sys/types.h>
            #include <sys/event.h>
            #include <sys/socket.h>
            #include <fcntl.h>
            #include <unistd.h>
            #include <thread>
            #if !TARGET_OS_OSX || TARGET_OS_MACCATALYST || TARGET_OS_SIMULATOR
            #error Native macOS required
            #endif
            #if !defined(__arm64__) || defined(__arm64e__) || __MAC_OS_X_VERSION_MIN_REQUIRED < 120000
            #error Requires arm64 and macOS 12 or newer
            #endif
            int main() {
                int queue = kqueue();
                fcntl(queue, F_SETFD, FD_CLOEXEC);
                kevent64_s events[3]{};
                events[0].filter = EVFILT_USER;
                events[0].flags = EV_ADD | EV_CLEAR;
                events[0].fflags = NOTE_TRIGGER;
                events[0].udata = 1;
                events[1].filter = EVFILT_READ;
                events[2].filter = EVFILT_WRITE;
                events[1].flags = events[2].flags = EV_DELETE;
                kevent64(queue, events, 3, nullptr, 0, 0, nullptr);
                close(queue);

                int fd = socket(AF_UNIX, SOCK_STREAM, 0);
                int flags = fcntl(fd, F_GETFL);
                fcntl(fd, F_SETFL, flags | O_NONBLOCK);
                int type{};
                socklen_t size = sizeof(type);
                getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size);
                sockaddr_storage addr{};
                size = sizeof(addr);
                getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &size);
                getpeername(fd, reinterpret_cast<sockaddr*>(&addr), &size);
                char byte{};
                send(fd, &byte, 1, MSG_NOSIGNAL | MSG_DONTWAIT);
                recv(fd, &byte, 1, MSG_DONTWAIT);
                close(fd);
                std::thread([] {}).join();
            }
        ]=] FORGE_PROBE_MACOS_KQUEUE)
    endfunction()
    _forge_probe_macos_kqueue()
else()
    unset(FORGE_PROBE_MACOS_KQUEUE CACHE)
    set(FORGE_PROBE_MACOS_KQUEUE OFF)
endif()

if(NOT "${FORGE_ENABLE_FORGE_IO_URING}" STREQUAL "OFF" AND
   NOT "${FORGE_ENABLE_FORGE_IO}" STREQUAL "OFF")
    _forge_probe_compile("
        #if !defined(__linux__)
        #error Linux only
        #endif
        #include <linux/io_uring.h>
        #include <sys/mman.h>
        #include <sys/syscall.h>
        #include <unistd.h>
        #if !defined(__NR_io_uring_setup)
        #error io_uring_setup syscall number unavailable
        #endif
        #if !defined(__NR_io_uring_enter)
        #error io_uring_enter syscall number unavailable
        #endif
        #if !defined(__NR_io_uring_register)
        #error io_uring_register syscall number unavailable
        #endif
        int main() {
            io_uring_params params{};
            io_uring_sqe sqe{};
            io_uring_cqe cqe{};
            const unsigned required_operations[] = {
                IORING_OP_NOP,
                IORING_OP_READ,
                IORING_OP_WRITE,
                IORING_OP_ASYNC_CANCEL};
            const unsigned required_registration = IORING_REGISTER_PROBE;
            const unsigned required_feature = IORING_FEAT_NODROP;
            const long required_syscalls[] = {
                __NR_io_uring_setup,
                __NR_io_uring_enter,
                __NR_io_uring_register};
            (void)params;
            (void)sqe;
            (void)cqe;
            (void)required_operations;
            (void)required_registration;
            (void)required_feature;
            (void)required_syscalls;
            (void)sizeof(io_uring_probe);
            return 0;
        }
    " FORGE_PROBE_LINUX_IO_URING)
else()
    set(FORGE_PROBE_LINUX_IO_URING OFF)
endif()

set(FORGE_HAS_FORGE_IO_BACKEND OFF)
set(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND OFF)
set(FORGE_HAS_FORGE_IO_WINDOWS_IOCP_BACKEND OFF)
set(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND OFF)
if("${FORGE_ENABLE_FORGE_IO}" STREQUAL "OFF")
    message(STATUS "CC Forge: forge::io backend disabled")
elseif(FORGE_PROBE_LINUX_EPOLL_EVENTFD)
    set(FORGE_HAS_FORGE_IO_BACKEND ON)
    set(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND ON)
    message(STATUS "CC Forge: forge::io linux epoll backend enabled")
elseif(FORGE_PROBE_WINDOWS_IOCP)
    set(FORGE_HAS_FORGE_IO_BACKEND ON)
    set(FORGE_HAS_FORGE_IO_WINDOWS_IOCP_BACKEND ON)
    message(STATUS "CC Forge: forge::io windows IOCP backend enabled")
elseif(FORGE_PROBE_MACOS_KQUEUE)
    set(FORGE_HAS_FORGE_IO_BACKEND ON)
    set(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND ON)
    message(STATUS "CC Forge: forge::io macOS kqueue backend enabled")
elseif("${FORGE_ENABLE_FORGE_IO}" STREQUAL "ON")
    message(FATAL_ERROR
        "FORGE_ENABLE_FORGE_IO=ON requires Linux epoll/eventfd, Windows IOCP "
        "or macOS kqueue (native arm64, deployment target 12.0 or newer)")
else()
    message(STATUS "CC Forge: forge::io backend unavailable - skipped")
endif()

set(FORGE_HAS_FORGE_IO_URING_BACKEND OFF)
if("${FORGE_ENABLE_FORGE_IO}" STREQUAL "OFF")
    # The io_uring proof backend is part of forge::io: disabling the parent
    # gate must disable it too, or the FORGE_ENABLE_FORGE_IO=OFF audit
    # (zero tests matching forge_io|example_forge_io) breaks.
    if("${FORGE_ENABLE_FORGE_IO_URING}" STREQUAL "ON")
        message(FATAL_ERROR
            "FORGE_ENABLE_FORGE_IO_URING=ON conflicts with FORGE_ENABLE_FORGE_IO=OFF")
    endif()
    message(STATUS "CC Forge: forge::io io_uring backend disabled (forge::io disabled)")
elseif("${FORGE_ENABLE_FORGE_IO_URING}" STREQUAL "OFF")
    message(STATUS "CC Forge: forge::io io_uring backend disabled")
elseif(FORGE_PROBE_LINUX_IO_URING)
    set(FORGE_HAS_FORGE_IO_URING_BACKEND ON)
    message(STATUS "CC Forge: forge::io io_uring backend enabled")
elseif("${FORGE_ENABLE_FORGE_IO_URING}" STREQUAL "ON")
    message(FATAL_ERROR
        "FORGE_ENABLE_FORGE_IO_URING=ON requires Linux io_uring UAPI support")
else()
    message(STATUS "CC Forge: forge::io io_uring backend unavailable - skipped")
endif()

_forge_header_target(_FORGE_FULL_TARGET forge forge)
if(_FORGE_PACKAGE_MODE)
    target_include_directories(${_FORGE_FULL_TARGET} INTERFACE
        "${FORGE_INCLUDE_DIR}")
else()
    target_include_directories(${_FORGE_FULL_TARGET} INTERFACE
        $<BUILD_INTERFACE:${FORGE_INCLUDE_DIR}>
        $<INSTALL_INTERFACE:include>
    )
endif()

target_link_libraries(${_FORGE_FULL_TARGET} INTERFACE forge::std)
_forge_apply_language_guard(${_FORGE_FULL_TARGET})

if(FORGE_HAS_FORGE_IO_BACKEND)
    target_compile_definitions(${_FORGE_FULL_TARGET} INTERFACE FORGE_HAS_FORGE_IO_BACKEND=1)
endif()
if(FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND)
    target_compile_definitions(${_FORGE_FULL_TARGET} INTERFACE FORGE_HAS_FORGE_IO_LINUX_EPOLL_BACKEND=1)
endif()
if(FORGE_HAS_FORGE_IO_WINDOWS_IOCP_BACKEND)
    target_compile_definitions(${_FORGE_FULL_TARGET} INTERFACE FORGE_HAS_FORGE_IO_WINDOWS_IOCP_BACKEND=1)
endif()
if(FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND)
    target_compile_definitions(${_FORGE_FULL_TARGET} INTERFACE FORGE_HAS_FORGE_IO_MACOS_KQUEUE_BACKEND=1)
endif()
if(FORGE_HAS_FORGE_IO_URING_BACKEND)
    target_compile_definitions(${_FORGE_FULL_TARGET} INTERFACE FORGE_HAS_FORGE_IO_URING_BACKEND=1)
endif()
if(_FORGE_RECIPE_INCLUDE_DIR)
    _forge_header_target(_FORGE_RECIPE_TARGET recipes)
    target_link_libraries(${_FORGE_RECIPE_TARGET} INTERFACE forge::forge)
    target_include_directories(${_FORGE_RECIPE_TARGET} INTERFACE "${_FORGE_RECIPE_INCLUDE_DIR}")
endif()
message(STATUS "CC Forge library configured: ${FORGE_INCLUDE_DIR}")
