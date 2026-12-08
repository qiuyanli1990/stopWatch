# Agora RTC prebuilt SDK component.
# Compiles aosl_mem_psram.c (the AOSL HAL memory shim) and links the two
# prebuilt static libraries. The --wrap flags below redirect Agora's AOSL
# allocations to PSRAM; -u forces the linker to extract the __wrap_* objects
# from this component before libaosl.a is processed (link-order safety).
idf_component_register(
    SRCS "aosl_mem_psram.c"
    INCLUDE_DIRS "." "include"
    PRIV_REQUIRES lwip pthread
)

target_link_directories(${COMPONENT_LIB} INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/libs")

add_prebuilt_library(rtsa "${CMAKE_CURRENT_SOURCE_DIR}/libs/libagora-rtc-sdk.a" PRIV_REQUIRES lwip pthread)
add_prebuilt_library(aosl "${CMAKE_CURRENT_SOURCE_DIR}/libs/libaosl.a" PRIV_REQUIRES lwip pthread)
target_link_libraries(${COMPONENT_LIB} INTERFACE rtsa aosl)

target_link_options(${COMPONENT_LIB} INTERFACE
    "-Wl,--wrap=aosl_hal_malloc"
    "-Wl,--wrap=aosl_hal_calloc"
    "-Wl,--wrap=aosl_hal_realloc"
    "-Wl,--wrap=aosl_hal_free"
    "-Wl,-u,__wrap_aosl_hal_malloc"
    "-Wl,-u,__wrap_aosl_hal_calloc"
    "-Wl,-u,__wrap_aosl_hal_realloc"
    "-Wl,-u,__wrap_aosl_hal_free"
)
