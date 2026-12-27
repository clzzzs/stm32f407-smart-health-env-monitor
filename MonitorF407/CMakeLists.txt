cmake_minimum_required(VERSION 3.22)
if(NOT CMAKE_TOOLCHAIN_FILE)
  set(CMAKE_TOOLCHAIN_FILE "${CMAKE_CURRENT_SOURCE_DIR}/cmake/arm-none-eabi.cmake" CACHE FILEPATH "Cross compiler")
endif()
project(MonitorF407 LANGUAGES C ASM)
option(LOCAL_CLOUD "Use private App/Inc/net_local.h" OFF)
set(CMAKE_C_STANDARD 11)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(rt Middlewares/Third_Party/FreeRTOS/Source)
set(hal Drivers/STM32F4xx_HAL_Driver)
file(GLOB app CONFIGURE_DEPENDS App/Src/*.c)
file(GLOB core CONFIGURE_DEPENDS Core/Src/*.c)
file(GLOB hal_src CONFIGURE_DEPENDS Drivers/STM32F4xx_HAL_Driver/Src/*.c)
list(FILTER hal_src EXCLUDE REGEX "_template\\.c$")
file(GLOB kernel Middlewares/Third_Party/FreeRTOS/Source/*.c)
add_executable(MonitorF407 ${app} ${core} ${hal_src} ${kernel}
    ${rt}/CMSIS_RTOS_V2/cmsis_os2.c
    ${rt}/portable/MemMang/heap_4.c
    cmake/ARM_CM4F/port.c cmake/startup_stm32f407xx.s cmake/baremetal.c)
set_target_properties(MonitorF407 PROPERTIES SUFFIX ".elf")
set(image MonitorF407)
if(LOCAL_CLOUD)
  target_compile_definitions(MonitorF407 PRIVATE LOCAL_CLOUD=1)
endif()
target_include_directories(MonitorF407 PRIVATE
    App/Inc Core/Inc ${hal}/Inc ${hal}/Inc/Legacy
    Drivers/CMSIS/Include Drivers/CMSIS/Device/ST/STM32F4xx/Include
    ${rt}/include ${rt}/CMSIS_RTOS_V2 cmake/ARM_CM4F)
target_compile_definitions(MonitorF407 PRIVATE STM32F407xx USE_HAL_DRIVER)
set(cpu -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard)
target_compile_options(MonitorF407 PRIVATE ${cpu} -Wall -Os -g3 -ffunction-sections -fdata-sections -fno-math-errno
    $<$<COMPILE_LANGUAGE:C>:-fstack-usage>)
set(ld "${CMAKE_CURRENT_SOURCE_DIR}/cmake/STM32F407XX_FLASH.ld")
target_link_options(MonitorF407 PRIVATE ${cpu} -nostartfiles --specs=nano.specs --specs=nosys.specs
    "-T${ld}" "-Wl,-Map=MonitorF407.map,--gc-sections,--print-memory-usage")
target_link_libraries(MonitorF407 PRIVATE m)
set_property(TARGET MonitorF407 APPEND PROPERTY LINK_DEPENDS "${ld}")
add_custom_command(TARGET MonitorF407 POST_BUILD
  COMMAND "${CMAKE_SIZE}" $<TARGET_FILE:MonitorF407>
  COMMAND "${CMAKE_OBJCOPY}" -O ihex $<TARGET_FILE:MonitorF407> ${image}.hex
  COMMAND "${CMAKE_OBJCOPY}" -O binary $<TARGET_FILE:MonitorF407> ${image}.bin VERBATIM)
