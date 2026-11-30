#include "renderer/pipeline.hpp"

#include "core/logger.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace db::renderer
{
namespace
{
bool check_vk(VkResult result, const char* operation)
{
    if (result == VK_SUCCESS)
    {
        return true;
    }
    SPDLOG_ERROR("{} failed with VkResult {}", operation, static_cast<int>(result));
    return false;
}

bool read_shader(const std::filesystem::path& shader_path, std::vector<char>& bytes)
{
    std::ifstream file(shader_path, std::ios::binary | std::ios::ate);
    if (!file)
    {
        SPDLOG_ERROR("Could not open shader file {}", shader_path.string());
        return false;
    }
    const std::streamsize size = file.tellg();
    if (size <= 0 || size % static_cast<std::streamsize>(sizeof(std::uint32_t)) != 0)
    {
        SPDLOG_ERROR("Shader file {} is empty or not valid SPIR-V", shader_path.string());
        return false;
    }
    bytes.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (!file.read(bytes.data(), size) || file.gcount() != size)
    {
        SPDLOG_ERROR("Could not read shader file {}", shader_path.string());
        bytes.clear();
        return false;
    }
    return true;
}

VkShaderModule create_shader_module(VkDevice device, const std::vector<char>& code)
{
    VkShaderModuleCreateInfo create_info{};
    create_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    create_info.codeSize = code.size();
    create_info.pCode = reinterpret_cast<const std::uint32_t*>(code.data());
    VkShaderModule module = VK_NULL_HANDLE;
    if (!check_vk(vkCreateShaderModule(device, &create_info, nullptr, &module),
                  "vkCreateShaderModule"))
    {
        return VK_NULL_HANDLE;
    }
    return module;
}
} // namespace

Pipeline::~Pipeline()
{
    destroy();
}

bool Pipeline::initialize(VulkanContext& context,
                          VkFormat color_format,
                          VkFormat depth_format,
                          const std::filesystem::path& shader_directory)
{
    destroy();
    if (context.device() == VK_NULL_HANDLE || color_format == VK_FORMAT_UNDEFINED ||
        depth_format == VK_FORMAT_UNDEFINED)
    {
        SPDLOG_ERROR("Cannot create graphics pipelines without a device and formats");
        return false;
    }
    if (!shader_directory.is_absolute())
    {
        SPDLOG_ERROR("Shader directory must be absolute: {}", shader_directory.string());
        return false;
    }

    std::vector<char> vertex_code;
    std::vector<char> fragment_code;
    std::vector<char> shadow_vertex_code;
    std::vector<char> shadow_fragment_code;
    if (!read_shader(shader_directory / "scene.vert.spv", vertex_code) ||
        !read_shader(shader_directory / "scene.frag.spv", fragment_code) ||
        !read_shader(shader_directory / "shadow.vert.spv", shadow_vertex_code) ||
        !read_shader(shader_directory / "shadow.frag.spv", shadow_fragment_code))
    {
        return false;
    }

    const VkDevice device = context.device();
    VkShaderModule vertex_module = VK_NULL_HANDLE;
    VkShaderModule fragment_module = VK_NULL_HANDLE;
    VkShaderModule shadow_vertex_module = VK_NULL_HANDLE;
    VkShaderModule shadow_fragment_module = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptor_set_layout = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline shadow_pipeline = VK_NULL_HANDLE;
    const auto cleanup = [&]()
    {
        if (vertex_module != VK_NULL_HANDLE)
        {
            vkDestroyShaderModule(device, vertex_module, nullptr);
        }
        if (fragment_module != VK_NULL_HANDLE)
        {
            vkDestroyShaderModule(device, fragment_module, nullptr);
        }
        if (shadow_vertex_module != VK_NULL_HANDLE)
        {
            vkDestroyShaderModule(device, shadow_vertex_module, nullptr);
        }
        if (shadow_fragment_module != VK_NULL_HANDLE)
        {
            vkDestroyShaderModule(device, shadow_fragment_module, nullptr);
        }
        if (pipeline != VK_NULL_HANDLE)
        {
            vkDestroyPipeline(device, pipeline, nullptr);
        }
        if (shadow_pipeline != VK_NULL_HANDLE)
        {
            vkDestroyPipeline(device, shadow_pipeline, nullptr);
        }
        if (pipeline_layout != VK_NULL_HANDLE)
        {
            vkDestroyPipelineLayout(device, pipeline_layout, nullptr);
        }
        if (descriptor_set_layout != VK_NULL_HANDLE)
        {
            vkDestroyDescriptorSetLayout(device, descriptor_set_layout, nullptr);
        }
    };

    vertex_module = create_shader_module(device, vertex_code);
    fragment_module = create_shader_module(device, fragment_code);
    shadow_vertex_module = create_shader_module(device, shadow_vertex_code);
    shadow_fragment_module = create_shader_module(device, shadow_fragment_code);
    if (vertex_module == VK_NULL_HANDLE || fragment_module == VK_NULL_HANDLE ||
        shadow_vertex_module == VK_NULL_HANDLE || shadow_fragment_module == VK_NULL_HANDLE)
    {
        cleanup();
        return false;
    }

    const std::array descriptor_bindings{
        VkDescriptorSetLayoutBinding{0,
                                     VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                                     1,
                                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                     nullptr},
        VkDescriptorSetLayoutBinding{
            1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        VkDescriptorSetLayoutBinding{2,
                                     VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                                     1,
                                     VK_SHADER_STAGE_FRAGMENT_BIT,
                                     nullptr}};
    VkDescriptorSetLayoutCreateInfo descriptor_set_layout_info{};
    descriptor_set_layout_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    descriptor_set_layout_info.bindingCount =
        static_cast<std::uint32_t>(descriptor_bindings.size());
    descriptor_set_layout_info.pBindings = descriptor_bindings.data();
    if (!check_vk(vkCreateDescriptorSetLayout(
                      device, &descriptor_set_layout_info, nullptr, &descriptor_set_layout),
                  "vkCreateDescriptorSetLayout"))
    {
        cleanup();
        return false;
    }

    constexpr VkPushConstantRange push_constant_range{
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 96};
    VkPipelineLayoutCreateInfo pipeline_layout_info{};
    pipeline_layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipeline_layout_info.setLayoutCount = 1;
    pipeline_layout_info.pSetLayouts = &descriptor_set_layout;
    pipeline_layout_info.pushConstantRangeCount = 1;
    pipeline_layout_info.pPushConstantRanges = &push_constant_range;
    if (!check_vk(vkCreatePipelineLayout(device, &pipeline_layout_info, nullptr, &pipeline_layout),
                  "vkCreatePipelineLayout"))
    {
        cleanup();
        return false;
    }

    constexpr VkVertexInputBindingDescription vertex_binding{0, 32, VK_VERTEX_INPUT_RATE_VERTEX};
    constexpr std::array vertex_attributes{
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
        VkVertexInputAttributeDescription{1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT, 24}};
    constexpr std::array shadow_vertex_attributes{
        VkVertexInputAttributeDescription{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
        VkVertexInputAttributeDescription{2, 0, VK_FORMAT_R32G32_SFLOAT, 24}};
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = 1;
    vertex_input.pVertexBindingDescriptions = &vertex_binding;
    vertex_input.vertexAttributeDescriptionCount =
        static_cast<std::uint32_t>(vertex_attributes.size());
    vertex_input.pVertexAttributeDescriptions = vertex_attributes.data();
    VkPipelineVertexInputStateCreateInfo shadow_vertex_input{};
    shadow_vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    shadow_vertex_input.vertexBindingDescriptionCount = 1;
    shadow_vertex_input.pVertexBindingDescriptions = &vertex_binding;
    shadow_vertex_input.vertexAttributeDescriptionCount =
        static_cast<std::uint32_t>(shadow_vertex_attributes.size());
    shadow_vertex_input.pVertexAttributeDescriptions = shadow_vertex_attributes.data();

    VkPipelineInputAssemblyStateCreateInfo input_assembly{};
    input_assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewport_state{};
    viewport_state.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport_state.viewportCount = 1;
    viewport_state.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterization{};
    rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterization.polygonMode = VK_POLYGON_MODE_FILL;
    rasterization.cullMode = VK_CULL_MODE_NONE;
    rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterization.lineWidth = 1.0F;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depth_stencil{};
    depth_stencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth_stencil.depthTestEnable = VK_TRUE;
    depth_stencil.depthWriteEnable = VK_TRUE;
    depth_stencil.depthCompareOp = VK_COMPARE_OP_LESS;

    constexpr VkDynamicState dynamic_states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic_state{};
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = static_cast<std::uint32_t>(std::size(dynamic_states));
    dynamic_state.pDynamicStates = dynamic_states;

    const std::array scene_stages{
        VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        nullptr,
                                        0,
                                        VK_SHADER_STAGE_VERTEX_BIT,
                                        vertex_module,
                                        "main",
                                        nullptr},
        VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        nullptr,
                                        0,
                                        VK_SHADER_STAGE_FRAGMENT_BIT,
                                        fragment_module,
                                        "main",
                                        nullptr}};
    VkPipelineColorBlendAttachmentState color_blend_attachment{};
    color_blend_attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                            VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo color_blend{};
    color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    color_blend.attachmentCount = 1;
    color_blend.pAttachments = &color_blend_attachment;
    VkPipelineRenderingCreateInfo scene_rendering{};
    scene_rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    scene_rendering.colorAttachmentCount = 1;
    scene_rendering.pColorAttachmentFormats = &color_format;
    scene_rendering.depthAttachmentFormat = depth_format;
    VkGraphicsPipelineCreateInfo scene_info{};
    scene_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    scene_info.pNext = &scene_rendering;
    scene_info.stageCount = static_cast<std::uint32_t>(scene_stages.size());
    scene_info.pStages = scene_stages.data();
    scene_info.pVertexInputState = &vertex_input;
    scene_info.pInputAssemblyState = &input_assembly;
    scene_info.pViewportState = &viewport_state;
    scene_info.pRasterizationState = &rasterization;
    scene_info.pMultisampleState = &multisample;
    scene_info.pDepthStencilState = &depth_stencil;
    scene_info.pColorBlendState = &color_blend;
    scene_info.pDynamicState = &dynamic_state;
    scene_info.layout = pipeline_layout;
    if (!check_vk(
            vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &scene_info, nullptr, &pipeline),
            "vkCreateGraphicsPipelines(scene)"))
    {
        cleanup();
        return false;
    }

    const std::array shadow_stages{
        VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        nullptr,
                                        0,
                                        VK_SHADER_STAGE_VERTEX_BIT,
                                        shadow_vertex_module,
                                        "main",
                                        nullptr},
        VkPipelineShaderStageCreateInfo{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                        nullptr,
                                        0,
                                        VK_SHADER_STAGE_FRAGMENT_BIT,
                                        shadow_fragment_module,
                                        "main",
                                        nullptr}};
    VkPipelineColorBlendStateCreateInfo no_color_blend{};
    no_color_blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    VkPipelineRenderingCreateInfo shadow_rendering{};
    shadow_rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    shadow_rendering.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    VkGraphicsPipelineCreateInfo shadow_info{};
    shadow_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    shadow_info.pNext = &shadow_rendering;
    shadow_info.stageCount = static_cast<std::uint32_t>(shadow_stages.size());
    shadow_info.pStages = shadow_stages.data();
    shadow_info.pVertexInputState = &shadow_vertex_input;
    shadow_info.pInputAssemblyState = &input_assembly;
    shadow_info.pViewportState = &viewport_state;
    shadow_info.pRasterizationState = &rasterization;
    shadow_info.pMultisampleState = &multisample;
    shadow_info.pDepthStencilState = &depth_stencil;
    shadow_info.pColorBlendState = &no_color_blend;
    shadow_info.pDynamicState = &dynamic_state;
    shadow_info.layout = pipeline_layout;
    if (!check_vk(vkCreateGraphicsPipelines(
                      device, VK_NULL_HANDLE, 1, &shadow_info, nullptr, &shadow_pipeline),
                  "vkCreateGraphicsPipelines(shadow)"))
    {
        cleanup();
        return false;
    }

    vkDestroyShaderModule(device, shadow_vertex_module, nullptr);
    vkDestroyShaderModule(device, shadow_fragment_module, nullptr);
    vkDestroyShaderModule(device, fragment_module, nullptr);
    vkDestroyShaderModule(device, vertex_module, nullptr);
    device_ = device;
    pipeline_ = pipeline;
    shadow_pipeline_ = shadow_pipeline;
    layout_ = pipeline_layout;
    descriptor_set_layout_ = descriptor_set_layout;
    format_ = color_format;
    depth_format_ = depth_format;
    return true;
}

void Pipeline::destroy() noexcept
{
    if (device_ != VK_NULL_HANDLE)
    {
        if (pipeline_ != VK_NULL_HANDLE)
        {
            vkDestroyPipeline(device_, pipeline_, nullptr);
        }
        if (shadow_pipeline_ != VK_NULL_HANDLE)
        {
            vkDestroyPipeline(device_, shadow_pipeline_, nullptr);
        }
        if (layout_ != VK_NULL_HANDLE)
        {
            vkDestroyPipelineLayout(device_, layout_, nullptr);
        }
        if (descriptor_set_layout_ != VK_NULL_HANDLE)
        {
            vkDestroyDescriptorSetLayout(device_, descriptor_set_layout_, nullptr);
        }
    }
    pipeline_ = VK_NULL_HANDLE;
    shadow_pipeline_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    descriptor_set_layout_ = VK_NULL_HANDLE;
    format_ = VK_FORMAT_UNDEFINED;
    depth_format_ = VK_FORMAT_UNDEFINED;
    device_ = VK_NULL_HANDLE;
}

VkPipeline Pipeline::handle() const noexcept
{
    return pipeline_;
}

VkPipeline Pipeline::shadow_handle() const noexcept
{
    return shadow_pipeline_;
}

VkPipelineLayout Pipeline::layout() const noexcept
{
    return layout_;
}

VkDescriptorSetLayout Pipeline::descriptor_set_layout() const noexcept
{
    return descriptor_set_layout_;
}

VkFormat Pipeline::format() const noexcept
{
    return format_;
}

VkFormat Pipeline::depth_format() const noexcept
{
    return depth_format_;
}
} // namespace db::renderer
