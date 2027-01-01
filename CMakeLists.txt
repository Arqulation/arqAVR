cmake_minimum_required(VERSION 3.13)
project(arqAVR C)

# The emulator's name, for people and for files
set(ARQ_NAME arqAVR)
set(ARQ_ID arq_avr)
set(ARQ_VERSION 1.0.1)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_compile_options(-Wall -Wextra)

if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/arqulators/CMakeLists.txt)
	message(FATAL_ERROR "${ARQ_NAME} builds with the arqulators submodule: git submodule update --init")
endif()
add_subdirectory(arqulators)

add_library(avr-machines STATIC src/avr/avr.c src/avr/debug.c src/avr/gdb.c src/avr/timer.c src/avr/eeprom.c src/arduboy/ssd1306.c src/arduboy/w25q.c src/arduboy/twi.c src/cart/cart.c src/arduboy/arduboy.c src/uzebox/uzebox.c src/uzebox/spiram.c src/uzebox/snesmouse.c src/uzebox/keyboard.c src/uzebox/usart.c src/uzebox/esp8266.c src/uzebox/net.c src/uzebox/sdcard.c src/cart/card.c)
target_include_directories(avr-machines PUBLIC src PRIVATE arqulators/deps/libretro-common/include)
find_package(Threads REQUIRED)
target_link_libraries(avr-machines PUBLIC ZLIB::ZLIB Threads::Threads ${CMAKE_DL_LIBS} m)
target_compile_options(avr-machines PRIVATE -O3)

# The libretro core
add_library(${ARQ_ID}_libretro SHARED libretro/libretro.c)
if(ANDROID)
	set_target_properties(${ARQ_ID}_libretro PROPERTIES OUTPUT_NAME ${ARQ_ID}_libretro_android)
endif()
target_compile_definitions(${ARQ_ID}_libretro PRIVATE ARQ_NAME="${ARQ_NAME}" ARQ_VERSION="${ARQ_VERSION}")
target_link_libraries(${ARQ_ID}_libretro avr-machines arqulators-libretro arqulators-archive ZLIB::ZLIB)
set_target_properties(${ARQ_ID}_libretro PROPERTIES PREFIX "")
target_link_options(${ARQ_ID}_libretro PRIVATE -Wl,--version-script=${ARQULATORS_LINK_SCRIPT} -Wl,--no-undefined)

# The standalone app: Arqulators' (arqulators/app) with the core linked in, named by app.cmake
option(ARQ_AVR_APP "Build the standalone SDL2 app" OFF)
if(ARQ_AVR_APP)
	arqulators_app(${ARQ_ID}-app DESCRIPTOR ${CMAKE_CURRENT_SOURCE_DIR}/app.cmake
		SOURCES libretro/libretro.c app/hooks.c INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/libretro
		LIBS avr-machines arqulators-libretro)
	target_compile_definitions(${ARQ_ID}-app PRIVATE ARQ_NAME="${ARQ_NAME}" ARQ_VERSION="${ARQ_VERSION}")
endif()

# The game loader's tests, and a frontend that checks the core's states replay exactly
add_executable(carttest tests/carttest.c)
target_link_libraries(carttest avr-machines)
# The CPU against the instruction set manual (tests/decode.sh checks its decoding against binutils)
add_executable(avrtest tests/avrtest.c)
target_link_libraries(avrtest avr-machines)
# Runs a game without a frontend, for pictures, hashes and speed
add_executable(avrun tests/avrun.c)
target_link_libraries(avrun avr-machines)
add_executable(sdtest tests/sdtest.c)
target_link_libraries(sdtest avr-machines)
add_executable(uzerun tests/uzerun.c)
target_link_libraries(uzerun avr-machines)
add_executable(statefuzz tests/statefuzz.c)
target_link_libraries(statefuzz avr-machines)
add_executable(ssdtest tests/ssdtest.c)
target_link_libraries(ssdtest avr-machines)
add_executable(avrrom tests/avr/avrrom.c)
target_link_libraries(avrrom avr-machines)
target_include_directories(avrrom PRIVATE arqulators/deps/libretro-common/include)
add_executable(coretest tests/coretest.c)
target_include_directories(coretest PRIVATE arqulators/libretro)
target_link_libraries(coretest ZLIB::ZLIB dl)
# The Uzebox's serial port and Wi-Fi adapter
if(NOT WIN32)
	add_executable(wifitest tests/wifitest.c)
	target_link_libraries(wifitest avr-machines)
endif()
