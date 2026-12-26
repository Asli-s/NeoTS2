# Stops the build when a pixel shader's storage buffers have the wrong Metal numbers, which only shows
# on a Mac, where the game then doesn't start. They count on from the shader's uniform buffers.
#   cmake -DSOURCE= -P metal_numbers.cmake
file(STRINGS ${SOURCE} uniforms REGEX "register\\(b[0-9]+, *space3\\)")
file(STRINGS ${SOURCE} buffers REGEX ": *STORAGE\\(")
list(LENGTH uniforms expected)
foreach(buffer IN LISTS buffers)
    if(NOT buffer MATCHES "STORAGE\\(t[0-9]+, *t${expected}\\)")
        message(FATAL_ERROR "${SOURCE}: Metal expects number t${expected} in: ${buffer}")
    endif()
    math(EXPR expected "${expected} + 1")
endforeach()
