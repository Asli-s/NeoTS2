# Makes the GLSL 1.20 of one HLSL shader for the OpenGL 2 renderer: dxc or glslc makes SPIR-V, SPIRV-Cross
# turns that into GLSL with its uniform blocks flattened to arrays (GLSL 1.20 has no blocks), and
# the varyings are named alike in both stages so the program links.
#   cmake -DSHADER_COMPILER= -DSHADER_COMPILER_KIND=dxc|glslc -DSPIRV_CROSS= -DSOURCE= -DPROFILE= -DSPIRV= -DOUTPUT= -DSTAGE=vert|frag -P glsl_shader.cmake
if(SHADER_COMPILER_KIND STREQUAL "glslc")
    set(compile -x hlsl -DGL2=1 -DNEOTS2_SPIRV=1 -fshader-stage=${STAGE} -fentry-point=main --target-env=vulkan1.1 -o ${SPIRV} ${SOURCE})
else()
    set(compile -nologo -spirv -fspv-target-env=vulkan1.1 -DGL2=1 -T ${PROFILE} -E main -Fo ${SPIRV} ${SOURCE})
endif()
execute_process(COMMAND ${SHADER_COMPILER} ${compile} RESULT_VARIABLE result ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "${SHADER_COMPILER_KIND} failed on ${SOURCE}:\n${errors}")
endif()
set(options --version 120 --flatten-ubo --remove-unused-variables)
if(STAGE STREQUAL "vert")
    # GL's clip space is -w .. w in depth, where Vulkan's and Direct3D's is 0 .. w.
    list(APPEND options --fixup-clipspace)
endif()
if(SHADER_COMPILER_KIND STREQUAL "glslc")
    # The renderer finds inputs, blocks and textures by the names dxc gives them, so glslc's get the same.
    foreach(location RANGE 15)
        list(APPEND options --rename-interface-variable in ${location} in_var_TEXCOORD${location})
        if(STAGE STREQUAL "vert")
            list(APPEND options --rename-interface-variable out ${location} out_var_TEXCOORD${location})
        endif()
    endforeach()
endif()
execute_process(
    COMMAND ${SPIRV_CROSS} ${SPIRV} ${options}
    OUTPUT_VARIABLE glsl RESULT_VARIABLE result ERROR_VARIABLE errors)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "spirv-cross failed on ${SOURCE}:\n${errors}")
endif()
if(SHADER_COMPILER_KIND STREQUAL "glslc")
    string(REGEX MATCHALL "uniform vec4 [A-Za-z0-9_]+" blocks "${glsl}")
    foreach(block ${blocks})
        string(REPLACE "uniform vec4 " "" block "${block}")
        string(REGEX REPLACE "([^A-Za-z0-9_])${block}\\[" "\\1type_${block}[" glsl "${glsl}")
    endforeach()
    file(READ ${SOURCE} hlsl)
    string(REGEX MATCHALL "[A-Za-z0-9_]+ *: *register\\(t[0-9]" textures "${hlsl}")
    foreach(texture ${textures})
        string(REGEX REPLACE " *:.*" "" texture "${texture}")
        string(REGEX REPLACE "SPIRV_Cross_Combined${texture}[A-Za-z0-9_]*Sampler" "${texture}" glsl "${glsl}")
    endforeach()
endif()
# Older SPIRV-Cross releases write isnan for HLSL's max, and GLSL 1.20 has no isnan.
string(FIND "${glsl}" "isnan(" nan_at)
if(NOT nan_at EQUAL -1)
    message(FATAL_ERROR "${SPIRV_CROSS} is too old for the OpenGL 2 renderer: its GLSL for ${SOURCE} uses isnan, "
                        "which GLSL 1.20 doesn't have. Use a newer spirv-cross (the Vulkan SDK 1.4.357 one works) "
                        "and point NEOTS2_SPIRV_CROSS at it.")
endif()
# Some drivers accept bit operators in GLSL 1.20, but Mesa refuses them as the standard says.
string(REGEX MATCH "[^&]&[^&]|[^|]\\|[^|]|<<|>>" bit_op "${glsl}")
if(bit_op)
    message(FATAL_ERROR "The GLSL made from ${SOURCE} uses a bit operator (${bit_op}), which GLSL 1.20 doesn't have. "
                        "Write the HLSL without bit operators, for example with floor, fmod and exp2.")
endif()
# A vertex shader's outputs and a fragment shader's inputs are the same varyings, named by their semantic.
if(STAGE STREQUAL "vert")
    string(REPLACE "out_var_" "v_" glsl "${glsl}")
else()
    string(REPLACE "in_var_" "v_" glsl "${glsl}")
endif()
file(WRITE ${OUTPUT} "${glsl}")
