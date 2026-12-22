# Stops the build when a compiled shader uses doubles. Cards without them, such as most Intel ones,
# refuse the whole shader, and dxc uses doubles for a choice between plain numbers.
#   cmake -DLISTING= -DOUTPUT= -DSOURCE= -P no_doubles.cmake
file(STRINGS ${LISTING} doubles REGEX "Double-precision floating point" LIMIT_COUNT 1)
file(REMOVE ${LISTING})
if(doubles)
    file(REMOVE ${OUTPUT})
    message(FATAL_ERROR "${SOURCE} uses doubles, which many graphics cards don't have. "
                        "Write the numbers it chooses between with an f, such as 0.5f.")
endif()
