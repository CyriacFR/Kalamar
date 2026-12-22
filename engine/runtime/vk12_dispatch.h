// Vulkan 1.2 build only. The recorder still intercepts vkCmd calls. Only its
// implementation calls these extension functions directly.
#pragma once
#define VK12_COMMANDS(X) \
    X(vkCmdBeginRendering, KHR) \
    X(vkCmdEndRendering, KHR) \
    X(vkCmdPipelineBarrier2, KHR) \
    X(vkCmdWriteTimestamp2, KHR) \
    X(vkCmdBindVertexBuffers2, EXT) \
    X(vkCmdSetCullMode, EXT) \
    X(vkCmdSetDepthBiasEnable, EXT) \
    X(vkCmdSetDepthCompareOp, EXT) \
    X(vkCmdSetDepthTestEnable, EXT) \
    X(vkCmdSetDepthWriteEnable, EXT) \
    X(vkCmdSetFrontFace, EXT) \
    X(vkCmdSetPrimitiveRestartEnable, EXT) \
    X(vkCmdSetPrimitiveTopology, EXT) \
    X(vkCmdSetRasterizerDiscardEnable, EXT) \
    X(vkCmdSetScissorWithCount, EXT) \
    X(vkCmdSetStencilOp, EXT) \
    X(vkCmdSetStencilTestEnable, EXT) \
    X(vkCmdSetViewportWithCount, EXT) \
    X(vkQueueSubmit2, KHR) \
    X(vkGetDeviceImageMemoryRequirements, KHR)

#define DECLARE(name, suffix) PFN_##name##suffix name##suffix##_ptr;
typedef struct { VK12_COMMANDS(DECLARE) } Vk12Dispatch;
#undef DECLARE
extern Vk12Dispatch vk12;
#define vkQueueSubmit2 vk12.vkQueueSubmit2KHR_ptr
#define vkGetDeviceImageMemoryRequirements vk12.vkGetDeviceImageMemoryRequirementsKHR_ptr
#ifdef VK_REC_IMPL
#define vkCmdBeginRendering vk12.vkCmdBeginRenderingKHR_ptr
#define vkCmdEndRendering vk12.vkCmdEndRenderingKHR_ptr
#define vkCmdPipelineBarrier2 vk12.vkCmdPipelineBarrier2KHR_ptr
#define vkCmdWriteTimestamp2 vk12.vkCmdWriteTimestamp2KHR_ptr
#define vkCmdBindVertexBuffers2 vk12.vkCmdBindVertexBuffers2EXT_ptr
#define vkCmdSetCullMode vk12.vkCmdSetCullModeEXT_ptr
#define vkCmdSetDepthBiasEnable vk12.vkCmdSetDepthBiasEnableEXT_ptr
#define vkCmdSetDepthCompareOp vk12.vkCmdSetDepthCompareOpEXT_ptr
#define vkCmdSetDepthTestEnable vk12.vkCmdSetDepthTestEnableEXT_ptr
#define vkCmdSetDepthWriteEnable vk12.vkCmdSetDepthWriteEnableEXT_ptr
#define vkCmdSetFrontFace vk12.vkCmdSetFrontFaceEXT_ptr
#define vkCmdSetPrimitiveRestartEnable vk12.vkCmdSetPrimitiveRestartEnableEXT_ptr
#define vkCmdSetPrimitiveTopology vk12.vkCmdSetPrimitiveTopologyEXT_ptr
#define vkCmdSetRasterizerDiscardEnable vk12.vkCmdSetRasterizerDiscardEnableEXT_ptr
#define vkCmdSetScissorWithCount vk12.vkCmdSetScissorWithCountEXT_ptr
#define vkCmdSetStencilOp vk12.vkCmdSetStencilOpEXT_ptr
#define vkCmdSetStencilTestEnable vk12.vkCmdSetStencilTestEnableEXT_ptr
#define vkCmdSetViewportWithCount vk12.vkCmdSetViewportWithCountEXT_ptr
#endif
