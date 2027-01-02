# Vulkan binding shifts, shared by the ShaderMake arguments and the engine's binding layouts.
# They must equal the defaults of nvrhi::VulkanBindingOffsets.
set(BS_VK_BINDING_SHIFT_T 0)
set(BS_VK_BINDING_SHIFT_S 128)
set(BS_VK_BINDING_SHIFT_B 256)
set(BS_VK_BINDING_SHIFT_U 384)

if(NOT SHADERMAKE_DXC_VK_PATH)
	message(FATAL_ERROR "DXC not found: install Vulkan SDK 1.4.363.1 and set VULKAN_SDK")
endif()

# The BanalShaders and EditorShaders targets arrive with the first HLSL sources (milestone M2.4).
