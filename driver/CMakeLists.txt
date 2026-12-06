cmake_minimum_required(VERSION 3.20)
project(HwidSpooferDriver C)
set(CMAKE_C_STANDARD 11)

# NOTE: Must be built from a WDK Developer Command Prompt with WDKContentRoot set.
# Example: set WDKContentRoot=C:\Program Files (x86)\Windows Kits\10\

if(NOT DEFINED ENV{WDKContentRoot})
    message(FATAL_ERROR "WDKContentRoot environment variable not set. Run from a WDK Developer Command Prompt.")
endif()

set(WDK_DIR "$ENV{WDKContentRoot}")

# Detect architecture
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(WDK_ARCH "x64")
else()
    set(WDK_ARCH "x86")
endif()

set(WDK_INC "${WDK_DIR}/Include/10.0.22621.0")
set(WDK_LIB "${WDK_DIR}/Lib/10.0.22621.0")

include_directories(
    "${WDK_INC}/km"
    "${WDK_INC}/km/crt"
    "${WDK_INC}/shared"
    "${WDK_INC}/um"
)

set(DRIVER_SOURCES
    driver.c
    seeds.c
    smbios.c
    acpi.c
    pcie.c
    cpuid.c
    gpu.c
    edid.c
    ram.c
    usb.c
    usbcache.c
    bluetooth.c
    audio.c
    tpm.c
    mountmgr.c
    nic.c
    raidunit.c
    spoofer.rc
)

add_executable(spoofer ${DRIVER_SOURCES})

set_target_properties(spoofer PROPERTIES
    OUTPUT_NAME "spoofer"
    SUFFIX ".sys"
)

target_compile_options(spoofer PRIVATE
    /kernel /GS- /GR- /EHs-c- /W4 /WX- /Zi /nodefaultlib
)

target_link_options(spoofer PRIVATE
    /DRIVER:WDM
    /SUBSYSTEM:NATIVE
    /ENTRY:GsDriverEntry
    /INCREMENTAL:NO
    /MERGE:_TEXT=.text
)

target_link_libraries(spoofer
    "${WDK_LIB}/km/${WDK_ARCH}/ntoskrnl.lib"
    "${WDK_LIB}/km/${WDK_ARCH}/hal.lib"
    "${WDK_LIB}/km/${WDK_ARCH}/wdm.lib"
    "${WDK_LIB}/km/${WDK_ARCH}/BufferOverflowK.lib"
)
