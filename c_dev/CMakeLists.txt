cmake_minimum_required(VERSION 3.15)
project(vsmod C)

# 1. Determine the running kernel version and header paths
execute_process(
    COMMAND uname -r
    OUTPUT_VARIABLE KERNEL_VERSION
    OUTPUT_STRIP_TRAILING_WHITESPACE
)
set(KDIR "/lib/modules/${KERNEL_VERSION}/build")

# 2. Inform CMake's indexer where the kernel headers are for IDE support
include_directories(
    ${KDIR}/include
    ${KDIR}/arch/x86/include
    ${KDIR}/arch/x86/include/generated
    ${KDIR}/include/generated/uapi
    ${KDIR}/arch/x86/include/uapi
    ${KDIR}/include/uapi
)

# 3. Add compiler definitions so the IDE understands kernel macros
add_compile_definitions(__KERNEL__ MODULE)

# 4. Create a dummy executable target so the IDE indexes your source files
add_executable(vsmod_ide cskull.c cpipe.c cpipe.h cbus.c cblk.c)
set_target_properties(vsmod_ide PROPERTIES EXCLUDE_FROM_ALL TRUE)

# 5. Define the actual compilation step that hands off the build to Kbuild
add_custom_target(vsmod ALL
    COMMAND sudo ${CMAKE_MAKE_PROGRAM} -C ${KDIR} M=${CMAKE_CURRENT_SOURCE_DIR} modules
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    COMMENT "Building kernel module via Kbuild..."
)

# 6. Define the clean target
add_custom_target(clean_vsmod
    COMMAND ${CMAKE_MAKE_PROGRAM} -C ${KDIR} M=${CMAKE_CURRENT_SOURCE_DIR} clean
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)