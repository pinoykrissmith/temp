// (inhale) What the translator may put in a program by what the device has: 8- and 16-bit integers (shaderInt8,
// shaderInt16). upstream's profile (vk_shader.cpp make_profile) says every device has them, and a module that declares the
// Int8 or Int16 capability without the feature is invalid (VUID-VkShaderModuleCreateInfo-pCode-08740): the driver need not
// accept it. Without them Eden converts through 32 bits. missing() goes into the program cache's stamp only when it is not
// 0, so every GPU that has both keeps its cache. HeyListen 6f82d229 (GPL-3.0); tests/test_shader_caps_inhale.py. (The
// 32-bit denorm modes of HeyListen 98f34e24 were here too: upstream's make_profile takes them from the device since v3.1.1)
// The same for 8- and 16-bit loads and stores in buffers (storageBuffer8BitAccess and the others): Adreno 6xx (Mesa's Turnip)
// has none of 8 bits, and its driver compiles one all the same, to something else. Eden's 32-bit forms take their place.
#pragma once
#include <cstdint>
#include <vulkan/vulkan.h>

struct InhaleShaderCaps {
    bool int8 = true, int16 = true, buffer8 = true, buffer16 = true;
    uint32_t missing() const { return (int8 ? 0u : 1u) | (int16 ? 0u : 2u) | (buffer8 ? 0u : 4u) | (buffer16 ? 0u : 8u); }   // (a bit each that the device lacks)
};

inline InhaleShaderCaps inhale_shader_caps(const VkPhysicalDeviceFeatures& f, const VkPhysicalDeviceVulkan12Features& f12,
                                           const VkPhysicalDeviceVulkan11Features& f11) {
    InhaleShaderCaps c;
    c.int8 = f12.shaderInt8 != VK_FALSE;
    c.int16 = f.shaderInt16 != VK_FALSE;
    c.buffer8 = f12.storageBuffer8BitAccess != VK_FALSE && f12.uniformAndStorageBuffer8BitAccess != VK_FALSE;
    c.buffer16 = f11.storageBuffer16BitAccess != VK_FALSE && f11.uniformAndStorageBuffer16BitAccess != VK_FALSE;
    return c;
}
