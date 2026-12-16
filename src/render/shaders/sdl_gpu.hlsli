// What the SPIR-V build path needs from the shaders. Both macros are empty for Direct3D 12.

// A texture and its sampler at the same register number are one combined image sampler.
#if defined(__spirv__) || defined(NEOTS2_SPIRV)
#define COMBINED [[vk::combinedImageSampler]]
#else
#define COMBINED
#endif

// A vertex input read from the attribute at this location, which must match its TEXCOORD number.
// Without it Vulkan numbers the inputs in the order they are declared.
#if defined(__spirv__) || defined(NEOTS2_SPIRV)
#define LOCATION(n) [[vk::location(n)]]
#else
#define LOCATION(n)
#endif

// A storage buffer is a ByteAddressBuffer. SDL gives Direct3D 12 raw buffers, and some graphics cards
// read a StructuredBuffer over one from the wrong place. This reads its four floats at a row.
#define ROW(buffer, row) asfloat(buffer.Load4(16 * (uint)(row)))

// The register of a pixel shader's storage buffer. Direct3D 12 and Vulkan count them on from the
// textures, Metal from the uniform buffers, in a space of their own so they don't meet a texture's number.
#ifdef NEOTS2_METAL
#define STORAGE(number, metalNumber) register(metalNumber, space4)
#else
#define STORAGE(number, metalNumber) register(number, space2)
#endif
