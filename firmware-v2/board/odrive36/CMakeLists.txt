# Firmware for ODrive 3.6 class boards (STM32F405RG, DRV8301).
#   cmake -B build -S board/odrive36 --toolchain board/odrive36/arm-gcc.cmake
#   cmake --build build
cmake_minimum_required(VERSION 3.20)
project(srp_firmware C CXX ASM)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
FetchContent_Declare(tinyusb
  URL https://github.com/hathach/tinyusb/archive/refs/tags/0.21.0.tar.gz
  URL_HASH SHA256=b7cdf35c5ccefb0f61640aff94a732ab4ebcb21498201e4a161545891b23ba01
  SOURCE_SUBDIR none)   # sources only, their build files are not used
FetchContent_Declare(cmsis_device
  URL https://github.com/STMicroelectronics/cmsis_device_f4/archive/refs/tags/v2.6.10.tar.gz
  URL_HASH SHA256=b0566d2e07f6f38d69f3ba78ffa8bbac6f393c5b0fa31dd9e84f2ab42994fe7b
  SOURCE_SUBDIR none)
FetchContent_Declare(cmsis_core
  URL https://github.com/STMicroelectronics/cmsis_core/archive/refs/tags/v5.9.0.tar.gz
  URL_HASH SHA256=6cbeb8e53d029f18bae2fbf4be3c33abdce8e8e1a27a2cab69a8550478614fc7
  SOURCE_SUBDIR none)
FetchContent_MakeAvailable(tinyusb cmsis_device cmsis_core)

set(CORE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../../core)
file(GLOB CORE CONFIGURE_DEPENDS ${CORE_DIR}/*.cpp)

add_library(vendor OBJECT
  ${tinyusb_SOURCE_DIR}/src/tusb.c
  ${tinyusb_SOURCE_DIR}/src/common/tusb_fifo.c
  ${tinyusb_SOURCE_DIR}/src/device/usbd.c
  ${tinyusb_SOURCE_DIR}/src/class/hid/hid_device.c
  ${tinyusb_SOURCE_DIR}/src/portable/synopsys/dwc2/dcd_dwc2.c
  ${tinyusb_SOURCE_DIR}/src/portable/synopsys/dwc2/dwc2_common.c
  ${cmsis_device_SOURCE_DIR}/Source/Templates/system_stm32f4xx.c
  ${cmsis_device_SOURCE_DIR}/Source/Templates/gcc/startup_stm32f405xx.s)
add_library(settings INTERFACE)
target_include_directories(settings INTERFACE ${CMAKE_CURRENT_SOURCE_DIR} ${CORE_DIR})
target_include_directories(settings SYSTEM INTERFACE
  ${tinyusb_SOURCE_DIR}/src ${cmsis_device_SOURCE_DIR}/Include ${cmsis_core_SOURCE_DIR}/Include)
target_compile_definitions(settings INTERFACE STM32F405xx HSE_VALUE=8000000 CFG_TUSB_MCU=OPT_MCU_STM32F4)
target_link_libraries(vendor PRIVATE settings)

add_executable(srp_firmware
  ${CORE} main.cpp hw.cpp drv8301.cpp flash.cpp wheel_bus.cpp usb.cpp $<TARGET_OBJECTS:vendor>)
target_link_libraries(srp_firmware PRIVATE settings m)
target_compile_options(srp_firmware PRIVATE -Wall -Wextra -Wshadow -Wdouble-promotion
  $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti -fno-threadsafe-statics>)
target_link_options(srp_firmware PRIVATE
  -T${CMAKE_CURRENT_SOURCE_DIR}/stm32f405.ld -Wl,--gc-sections -Wl,-Map=srp_firmware.map
  -Wl,--print-memory-usage --specs=nano.specs --specs=nosys.specs)
set_target_properties(srp_firmware PROPERTIES SUFFIX .elf
  LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/stm32f405.ld)
add_custom_command(TARGET srp_firmware POST_BUILD
  COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:srp_firmware> srp_firmware.hex
  COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:srp_firmware> srp_firmware.bin)
