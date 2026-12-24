// Vulkan 1.3 backend: compute-only Whitted tracer over VK_KHR_ray_query, one frame in flight.
#define GLFW_INCLUDE_NONE
#include "renderer.h"
#include <GLFW/glfw3.h>
#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_vulkan.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "bluenoise.h"

namespace {
constexpr uint32_t kSpvTrace[] =
#include "trace0.inc"
    ;
constexpr uint32_t kSpvRefine[] =
#include "trace1.inc"
    ;
constexpr uint32_t kSpvAccumulate[] =
#include "trace2.inc"
    ;
constexpr uint32_t kSpvHeight[] =
#include "height.inc"
    ;
constexpr uint32_t kSpvEdges[] =
#include "edges.inc"
    ;
constexpr uint32_t kSpvDither[] =
#include "dither.inc"
    ;
constexpr int kMaxPrims = 4096, kMaxMats = 1024, kBlock = 64, kVerts = (kGrid + 1) * (kGrid + 1);
constexpr VkMemoryPropertyFlags kLocal = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, kHost = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
constexpr VkBufferUsageFlags kStorage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
constexpr VkBufferUsageFlags kAccelInput = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;

[[noreturn]] void fail(const char* what) { std::fprintf(stderr, "Thryce: %s\n", what); std::exit(1); }
void check(VkResult r, const char* what) { if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { std::fprintf(stderr, "Thryce: %s failed (VkResult %d)\n", what, int(r)); std::exit(1); } }

VKAPI_ATTR VkBool32 VKAPI_CALL onMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT, const VkDebugUtilsMessengerCallbackDataEXT* d, void*) {
  std::fprintf(stderr, "[Vulkan] %s\n", d->pMessage);
  return VK_FALSE;
}
template <class T> T sType(VkStructureType t) { T s{}; s.sType = t; return s; }
}  // namespace

// --- device ----------------------------------------------------------------------------------------
Renderer::Renderer(GLFWwindow* window, bool validation) : window_(window) {
  createDevice(validation);
  auto pi = sType<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
  pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT; pi.queueFamilyIndex = family_;
  check(vkCreateCommandPool(device_, &pi, nullptr, &pool_), "command pool");
  auto ai = sType<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
  ai.commandPool = pool_; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY; ai.commandBufferCount = 1;
  check(vkAllocateCommandBuffers(device_, &ai, &cmd_), "command buffer");
  const auto fi = sType<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
  check(vkCreateFence(device_, &fi, nullptr, &fence_), "fence");
  auto qi = sType<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO);
  qi.queryType = VK_QUERY_TYPE_TIMESTAMP; qi.queryCount = 4;
  check(vkCreateQueryPool(device_, &qi, nullptr, &queries_), "query pool");
  createPipelines();

  frame_ = buffer(sizeof(Frame), kStorage, kHost | kLocal);
  prims_ = buffer(sizeof(Prim) * kMaxPrims, kStorage, kHost | kLocal);
  groups_ = buffer(sizeof(Group) * kMaxPrims, kStorage, kHost | kLocal);
  mats_ = buffer(sizeof(Material) * kMaxMats, kStorage, kHost | kLocal);
  heights_ = buffer(sizeof(float) * kVerts, kStorage, kHost | kLocal);
  vertices_ = buffer(sizeof(float) * 3 * kVerts, kStorage | kAccelInput, kLocal);
  indices_ = buffer(sizeof(uint32_t) * 6 * kGrid * kGrid, kAccelInput, kHost | kLocal);
  boxes_ = buffer(sizeof(VkAabbPositionsKHR) * kMaxPrims, kAccelInput, kHost | kLocal);
  instances_ = buffer(sizeof(VkAccelerationStructureInstanceKHR) * 2, kAccelInput, kHost | kLocal);
  noise_ = buffer(sizeof(float) * 4096, kStorage, kHost | kLocal);
  std::memcpy(noise_.map, blueNoise().data(), sizeof(float) * 4096);
  auto* ix = static_cast<uint32_t*>(indices_.map);
  for (uint32_t z = 0; z < uint32_t(kGrid); ++z) for (uint32_t x = 0; x < uint32_t(kGrid); ++x) {
    const uint32_t a = z * (kGrid + 1) + x, b = a + 1, c = a + kGrid + 1, d = c + 1;
    const uint32_t quad[6] = {a, c, b, b, c, d};
    std::memcpy(ix, quad, sizeof quad); ix += 6;
  }
  gradient_ = image(VK_FORMAT_R16G16B16A16_SFLOAT, kGrid + 1, kGrid + 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
  begin();
  transition(gradient_.handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
  submit();
  resize(16, 16);
  if (window_) createSwapchain();
}

void Renderer::createDevice(bool validation) {
  auto app = sType<VkApplicationInfo>(VK_STRUCTURE_TYPE_APPLICATION_INFO);
  app.pApplicationName = "Thryce"; app.apiVersion = VK_API_VERSION_1_3;
  std::vector<const char*> ext, layers;
  if (window_) { uint32_t n = 0; const char** names = glfwGetRequiredInstanceExtensions(&n); ext.assign(names, names + n); }
  if (validation) {
    uint32_t n = 0; vkEnumerateInstanceLayerProperties(&n, nullptr);
    std::vector<VkLayerProperties> all(n); vkEnumerateInstanceLayerProperties(&n, all.data());
    for (const auto& l : all) if (!std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation")) { layers.push_back("VK_LAYER_KHRONOS_validation"); ext.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME); }
    if (layers.empty()) std::fprintf(stderr, "validation layer is not installed; continuing without it\n");
  }
  auto ii = sType<VkInstanceCreateInfo>(VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO);
  ii.pApplicationInfo = &app; ii.enabledExtensionCount = uint32_t(ext.size()); ii.ppEnabledExtensionNames = ext.data(); ii.enabledLayerCount = uint32_t(layers.size()); ii.ppEnabledLayerNames = layers.data();
  check(vkCreateInstance(&ii, nullptr, &instance_), "Vulkan instance");
  if (!layers.empty()) {
    auto mi = sType<VkDebugUtilsMessengerCreateInfoEXT>(VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT);
    mi.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    mi.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT; mi.pfnUserCallback = onMessage;
    const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance_, "vkCreateDebugUtilsMessengerEXT"));
    if (create) create(instance_, &mi, nullptr, &messenger_);
  }
  if (window_) check(glfwCreateWindowSurface(instance_, window_, nullptr, &surface_), "window surface");

  std::vector<const char*> need = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
  if (window_) need.push_back(VK_KHR_SWAPCHAIN_EXTENSION_NAME);
  uint32_t n = 0; vkEnumeratePhysicalDevices(instance_, &n, nullptr);
  std::vector<VkPhysicalDevice> gpus(n); vkEnumeratePhysicalDevices(instance_, &n, gpus.data());
  int bestScore = -1;
  for (VkPhysicalDevice g : gpus) {
    VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(g, &p);
    uint32_t e = 0; vkEnumerateDeviceExtensionProperties(g, nullptr, &e, nullptr);
    std::vector<VkExtensionProperties> have(e); vkEnumerateDeviceExtensionProperties(g, nullptr, &e, have.data());
    bool ok = p.apiVersion >= VK_API_VERSION_1_3;
    for (const char* name : need) ok = ok && std::any_of(have.begin(), have.end(), [&](const auto& x) { return !std::strcmp(x.extensionName, name); });
    uint32_t q = 0; vkGetPhysicalDeviceQueueFamilyProperties(g, &q, nullptr);
    std::vector<VkQueueFamilyProperties> fams(q); vkGetPhysicalDeviceQueueFamilyProperties(g, &q, fams.data());
    int family = -1;
    for (uint32_t i = 0; i < q && family < 0; ++i) {
      VkBool32 shows = VK_TRUE;
      if (window_) vkGetPhysicalDeviceSurfaceSupportKHR(g, i, surface_, &shows);
      if ((fams[i].queueFlags & VK_QUEUE_COMPUTE_BIT) && (fams[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && shows && fams[i].timestampValidBits) family = int(i);
    }
    const int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 2 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 1 : 0;
    if (ok && family >= 0 && score > bestScore) { bestScore = score; gpu_ = g; family_ = uint32_t(family); tick_ = p.limits.timestampPeriod * 1e-6f; std::memcpy(device, p.deviceName, sizeof device); }
  }
  if (!gpu_) fail("no Vulkan 1.3 GPU with hardware ray queries found");
  auto as = sType<VkPhysicalDeviceAccelerationStructurePropertiesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR);
  auto p2 = sType<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2); p2.pNext = &as;
  vkGetPhysicalDeviceProperties2(gpu_, &p2);
  scratchAlign_ = std::max<VkDeviceSize>(as.minAccelerationStructureScratchOffsetAlignment, 1);

  const float priority = 1;
  auto qi = sType<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
  qi.queueFamilyIndex = family_; qi.queueCount = 1; qi.pQueuePriorities = &priority;
  auto rq = sType<VkPhysicalDeviceRayQueryFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR); rq.rayQuery = VK_TRUE;
  auto af = sType<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR); af.accelerationStructure = VK_TRUE; af.pNext = &rq;
  auto f13 = sType<VkPhysicalDeviceVulkan13Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES); f13.synchronization2 = VK_TRUE; f13.dynamicRendering = VK_TRUE; f13.maintenance4 = VK_TRUE; f13.pNext = &af;
  auto f12 = sType<VkPhysicalDeviceVulkan12Features>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES); f12.bufferDeviceAddress = VK_TRUE; f12.scalarBlockLayout = VK_TRUE; f12.pNext = &f13;
  auto f2 = sType<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2); f2.features.shaderStorageImageExtendedFormats = VK_TRUE; f2.pNext = &f12;
  auto di = sType<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
  di.pNext = &f2; di.queueCreateInfoCount = 1; di.pQueueCreateInfos = &qi; di.enabledExtensionCount = uint32_t(need.size()); di.ppEnabledExtensionNames = need.data();
  check(vkCreateDevice(gpu_, &di, nullptr, &device_), "Vulkan device");
  vkGetDeviceQueue(device_, family_, 0, &queue_);
  auto get = [&]<class T>(T& fn, const char* name) { fn = reinterpret_cast<T>(vkGetDeviceProcAddr(device_, name)); if (!fn) fail(name); };
  get(createAccel_, "vkCreateAccelerationStructureKHR"); get(destroyAccel_, "vkDestroyAccelerationStructureKHR"); get(buildAccel_, "vkCmdBuildAccelerationStructuresKHR");
  get(accelSizes_, "vkGetAccelerationStructureBuildSizesKHR"); get(accelAddress_, "vkGetAccelerationStructureDeviceAddressKHR");
}

void Renderer::createPipelines() {
  constexpr VkDescriptorType B = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, I = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
  const VkDescriptorType types[] = {B, B, B, B, B, B, I, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, I, I, B, I, B, B, B, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR};
  VkDescriptorSetLayoutBinding bind[16];
  for (uint32_t i = 0; i < 16; ++i) bind[i] = {i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  auto li = sType<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO); li.bindingCount = 16; li.pBindings = bind;
  check(vkCreateDescriptorSetLayout(device_, &li, nullptr, &setLayout_), "descriptor layout");
  const VkDescriptorPoolSize sizes[] = {{B, 10}, {I, 4}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1}};
  auto pi = sType<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO); pi.maxSets = 1; pi.poolSizeCount = 4; pi.pPoolSizes = sizes;
  check(vkCreateDescriptorPool(device_, &pi, nullptr, &descriptors_), "descriptor pool");
  auto ai = sType<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO); ai.descriptorPool = descriptors_; ai.descriptorSetCount = 1; ai.pSetLayouts = &setLayout_;
  check(vkAllocateDescriptorSets(device_, &ai, &set_), "descriptor set");
  const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, 8};
  auto pl = sType<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO); pl.setLayoutCount = 1; pl.pSetLayouts = &setLayout_; pl.pushConstantRangeCount = 1; pl.pPushConstantRanges = &push;
  check(vkCreatePipelineLayout(device_, &pl, nullptr, &layout_), "pipeline layout");
  auto si = sType<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO); si.magFilter = si.minFilter = VK_FILTER_LINEAR;
  si.addressModeU = si.addressModeV = si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  check(vkCreateSampler(device_, &si, nullptr, &sampler_), "sampler");
  const struct { const uint32_t* code; size_t size; } spv[kPipes] = {{kSpvTrace, sizeof kSpvTrace}, {kSpvRefine, sizeof kSpvRefine}, {kSpvAccumulate, sizeof kSpvAccumulate}, {kSpvHeight, sizeof kSpvHeight}, {kSpvEdges, sizeof kSpvEdges}, {kSpvDither, sizeof kSpvDither}};
  for (int i = 0; i < kPipes; ++i) {
    auto mi = sType<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO); mi.codeSize = spv[i].size; mi.pCode = spv[i].code;
    VkShaderModule module; check(vkCreateShaderModule(device_, &mi, nullptr, &module), "shader module");
    auto ci = sType<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO);
    ci.stage = sType<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO); ci.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; ci.stage.module = module; ci.stage.pName = "main"; ci.layout = layout_;
    check(vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &ci, nullptr, &pipes_[i]), "compute pipeline");
    vkDestroyShaderModule(device_, module, nullptr);
  }
}

// --- resources ---------------------------------------------------------------------------------------
uint32_t Renderer::memoryType(uint32_t allowed, VkMemoryPropertyFlags want) const {
  VkPhysicalDeviceMemoryProperties m; vkGetPhysicalDeviceMemoryProperties(gpu_, &m);
  for (VkMemoryPropertyFlags w : {want, want & ~kLocal, want & ~VkMemoryPropertyFlags(VK_MEMORY_PROPERTY_HOST_CACHED_BIT)})
    for (uint32_t i = 0; i < m.memoryTypeCount; ++i) if ((allowed >> i & 1u) && (m.memoryTypes[i].propertyFlags & w) == w) return i;
  fail("no suitable memory type");
}
Renderer::Buffer Renderer::buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags flags) {
  Buffer b; b.size = size;
  auto bi = sType<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO); bi.size = size; bi.usage = usage;
  check(vkCreateBuffer(device_, &bi, nullptr, &b.handle), "buffer");
  VkMemoryRequirements r; vkGetBufferMemoryRequirements(device_, b.handle, &r);
  auto fi = sType<VkMemoryAllocateFlagsInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO); fi.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
  auto ai = sType<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO); ai.allocationSize = r.size; ai.memoryTypeIndex = memoryType(r.memoryTypeBits, flags);
  const bool addressed = usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  if (addressed) ai.pNext = &fi;
  check(vkAllocateMemory(device_, &ai, nullptr, &b.memory), "buffer memory");
  check(vkBindBufferMemory(device_, b.handle, b.memory, 0), "bind buffer");
  if (flags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) check(vkMapMemory(device_, b.memory, 0, VK_WHOLE_SIZE, 0, &b.map), "map buffer");
  if (addressed) { auto di = sType<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO); di.buffer = b.handle; b.address = vkGetBufferDeviceAddress(device_, &di); }
  return b;
}
Renderer::Image Renderer::image(VkFormat format, int w, int h, VkImageUsageFlags usage) {
  Image m;
  auto ii = sType<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
  ii.imageType = VK_IMAGE_TYPE_2D; ii.format = format; ii.extent = {uint32_t(w), uint32_t(h), 1}; ii.mipLevels = ii.arrayLayers = 1; ii.samples = VK_SAMPLE_COUNT_1_BIT; ii.usage = usage;
  check(vkCreateImage(device_, &ii, nullptr, &m.handle), "image");
  VkMemoryRequirements r; vkGetImageMemoryRequirements(device_, m.handle, &r);
  auto ai = sType<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO); ai.allocationSize = r.size; ai.memoryTypeIndex = memoryType(r.memoryTypeBits, kLocal);
  check(vkAllocateMemory(device_, &ai, nullptr, &m.memory), "image memory");
  check(vkBindImageMemory(device_, m.handle, m.memory, 0), "bind image");
  if (usage & (VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)) {
    auto vi = sType<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO); vi.image = m.handle; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device_, &vi, nullptr, &m.view), "image view");
  }
  return m;
}
void Renderer::destroy(Buffer& b) { vkDestroyBuffer(device_, b.handle, nullptr); vkFreeMemory(device_, b.memory, nullptr); b = {}; }
void Renderer::destroy(Image& m) { vkDestroyImageView(device_, m.view, nullptr); vkDestroyImage(device_, m.handle, nullptr); vkFreeMemory(device_, m.memory, nullptr); m = {}; }
void Renderer::destroy(Accel& a) { if (a.handle) destroyAccel_(device_, a.handle, nullptr); destroy(a.storage); destroy(a.scratch); a = {}; }

void Renderer::resize(int w, int h) {
  if (w == width && h == height) return;
  width = w; height = h;
  for (Image* m : {&color_, &accum_, &result_, &rgb565_}) destroy(*m);
  for (Buffer* b : {&edges_, &carry_, &line_, &read_}) destroy(*b);
  color_ = image(VK_FORMAT_R32_UINT, w, h, VK_IMAGE_USAGE_STORAGE_BIT);
  accum_ = image(VK_FORMAT_R32G32B32A32_SFLOAT, w, h, VK_IMAGE_USAGE_STORAGE_BIT);
  result_ = image(VK_FORMAT_R16_UINT, w, h, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
  rgb565_ = image(VK_FORMAT_R5G6B5_UNORM_PACK16, w, h, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);  // same bits, displayable
  const int blocks = (h + kBlock - 1) / kBlock, pitch = w + 4;
  edges_ = buffer(16 + VkDeviceSize(w) * VkDeviceSize(h) * 4, kStorage | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, kLocal);
  carry_ = buffer(VkDeviceSize(blocks) * kBlock * 36, kStorage, kLocal);
  line_ = buffer(VkDeviceSize(blocks + 1) * VkDeviceSize(pitch) * 12, kStorage, kHost | kLocal);
  read_ = buffer((VkDeviceSize(w) * VkDeviceSize(h) * 2 + 3) & ~VkDeviceSize(3), VK_BUFFER_USAGE_TRANSFER_DST_BIT, kHost | VK_MEMORY_PROPERTY_HOST_CACHED_BIT);
  std::memset(line_.map, 0, size_t(line_.size));
  auto* top = static_cast<float*>(line_.map);  // row -1 carries noise: no start-up pattern in the first scanlines
  for (int x = 0; x < w + 2; ++x) for (int c = 0; c < 3; ++c) top[x * 3 + c] = blueNoise()[size_t(((x * 4 + c) * 1031) & 4095)];
  begin();
  for (const Image* m : {&color_, &accum_, &result_, &rgb565_}) transition(m->handle, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
  submit();
  if (scene_.handle) writeDescriptors();
}

void Renderer::writeDescriptors() {
  const Buffer* buffers[16] = {&frame_, &prims_, &groups_, &mats_, &heights_, &vertices_, nullptr, nullptr, nullptr, nullptr, &edges_, nullptr, &noise_, &carry_, &line_, nullptr};
  const Image* images[16] = {}; images[6] = images[7] = &gradient_; images[8] = &color_; images[9] = &accum_; images[11] = &result_;
  VkDescriptorBufferInfo bi[16]; VkDescriptorImageInfo ii[16]; VkWriteDescriptorSet w[16]; uint32_t n = 0;
  auto as = sType<VkWriteDescriptorSetAccelerationStructureKHR>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR); as.accelerationStructureCount = 1; as.pAccelerationStructures = &scene_.handle;
  for (uint32_t i = 0; i < 16; ++i) {
    if (i == 15 && !scene_.handle) continue;
    VkWriteDescriptorSet& d = w[n++] = sType<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    d.dstSet = set_; d.dstBinding = i; d.descriptorCount = 1;
    if (buffers[i]) { bi[i] = {buffers[i]->handle, 0, VK_WHOLE_SIZE}; d.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; d.pBufferInfo = &bi[i]; }
    else if (images[i]) { ii[i] = {i == 7 ? sampler_ : VK_NULL_HANDLE, images[i]->view, VK_IMAGE_LAYOUT_GENERAL}; d.descriptorType = i == 7 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; d.pImageInfo = &ii[i]; }
    else { d.descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR; d.pNext = &as; }
  }
  vkUpdateDescriptorSets(device_, n, w, 0, nullptr);
}

// --- commands ----------------------------------------------------------------------------------------
void Renderer::begin() {
  auto bi = sType<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO); bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(cmd_, &bi), "begin commands");
}
void Renderer::submit(VkSemaphore wait, VkSemaphore signal) {
  check(vkEndCommandBuffer(cmd_), "end commands");
  auto ci = sType<VkCommandBufferSubmitInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO); ci.commandBuffer = cmd_;
  auto wi = sType<VkSemaphoreSubmitInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO); wi.semaphore = wait; wi.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
  auto si = wi; si.semaphore = signal;
  auto s = sType<VkSubmitInfo2>(VK_STRUCTURE_TYPE_SUBMIT_INFO_2);
  s.commandBufferInfoCount = 1; s.pCommandBufferInfos = &ci; s.waitSemaphoreInfoCount = wait ? 1 : 0; s.pWaitSemaphoreInfos = &wi; s.signalSemaphoreInfoCount = signal ? 1 : 0; s.pSignalSemaphoreInfos = &si;
  check(vkQueueSubmit2(queue_, 1, &s, fence_), "queue submit");
  check(vkWaitForFences(device_, 1, &fence_, VK_TRUE, ~0ull), "fence wait");
  check(vkResetFences(device_, 1, &fence_), "fence reset");
}
void Renderer::computeBarrier(VkAccessFlags2 extra, VkPipelineStageFlags2 stage) {
  auto b = sType<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2);
  b.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | (stage & ~VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT & ~VK_PIPELINE_STAGE_2_HOST_BIT); b.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
  if (stage & VK_PIPELINE_STAGE_2_TRANSFER_BIT) b.srcAccessMask |= VK_ACCESS_2_TRANSFER_WRITE_BIT;
  if (stage & VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR) b.srcAccessMask |= VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
  b.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | stage; b.dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | extra;
  auto d = sType<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO); d.memoryBarrierCount = 1; d.pMemoryBarriers = &b;
  vkCmdPipelineBarrier2(cmd_, &d);
}
void Renderer::transition(VkImage m, VkImageLayout from, VkImageLayout to) {
  auto b = sType<VkImageMemoryBarrier2>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2);
  b.srcStageMask = b.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT; b.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
  b.oldLayout = from; b.newLayout = to; b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = m; b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  auto d = sType<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO); d.imageMemoryBarrierCount = 1; d.pImageMemoryBarriers = &b;
  vkCmdPipelineBarrier2(cmd_, &d);
}
void Renderer::dispatch(Pipe pipe, uint32_t x, uint32_t y, int push0, int push1) {
  const int push[2] = {push0, push1};
  vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, pipes_[pipe]);
  vkCmdPushConstants(cmd_, layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof push, push);
  vkCmdDispatch(cmd_, x, y, 1);
}

void Renderer::build(Accel& a, VkAccelerationStructureTypeKHR type, const VkAccelerationStructureGeometryKHR& geometry, uint32_t primitives, bool fastBuild) {
  auto bi = sType<VkAccelerationStructureBuildGeometryInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
  bi.type = type; bi.flags = fastBuild ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
  bi.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR; bi.geometryCount = 1; bi.pGeometries = &geometry;
  if (!a.handle) {  // sized for the maximum once, rebuilt in place afterwards
    const uint32_t most = type == VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR ? 2u : geometry.geometryType == VK_GEOMETRY_TYPE_AABBS_KHR ? uint32_t(kMaxPrims) : primitives;
    auto sizes = sType<VkAccelerationStructureBuildSizesInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
    accelSizes_(device_, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &bi, &most, &sizes);
    a.storage = buffer(sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, kLocal);
    a.scratch = buffer(sizes.buildScratchSize + scratchAlign_, kStorage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, kLocal);
    auto ci = sType<VkAccelerationStructureCreateInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR); ci.buffer = a.storage.handle; ci.size = sizes.accelerationStructureSize; ci.type = type;
    check(createAccel_(device_, &ci, nullptr, &a.handle), "acceleration structure");
    auto di = sType<VkAccelerationStructureDeviceAddressInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR); di.accelerationStructure = a.handle;
    a.address = accelAddress_(device_, &di);
  }
  bi.dstAccelerationStructure = a.handle; bi.scratchData.deviceAddress = (a.scratch.address + scratchAlign_ - 1) / scratchAlign_ * scratchAlign_;
  VkAccelerationStructureBuildRangeInfoKHR range{}; range.primitiveCount = primitives;
  const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
  buildAccel_(cmd_, 1, &bi, &ranges);
}

// --- frame -------------------------------------------------------------------------------------------
void Renderer::setScene(const Scene& s) {
  std::vector<Prim> prims; std::vector<Group> groups;
  buildPrims(s, prims, groups);
  while (!groups.empty() && groups.back().first + groups.back().count > kMaxPrims) groups.pop_back();
  const size_t primCount = groups.empty() ? 0 : size_t(groups.back().first + groups.back().count);
  std::memcpy(prims_.map, prims.data(), primCount * sizeof(Prim));
  std::memcpy(groups_.map, groups.data(), groups.size() * sizeof(Group));
  const std::vector<Material> fallback{make<Material>()};
  const auto& mats = s.mats.empty() ? fallback : s.mats;
  std::memcpy(mats_.map, mats.data(), std::min(mats.size(), size_t(kMaxMats)) * sizeof(Material));
  groupCount_ = int(groups.size());

  std::vector<uint8_t> key(groups.size() * sizeof(Group));
  if (!key.empty()) std::memcpy(key.data(), groups.data(), key.size());
  const bool land = !built_ || std::memcmp(&terrain_, &s.ter, sizeof(Terrain)) != 0, solids = !built_ || key != solidsKey_;
  if (!land && !solids) return;
  Frame f = makeFrame(s, std::max(width, 16), std::max(height, 16), 0); f.grid = kGrid;
  std::memcpy(frame_.map, &f, sizeof f);
  if (!built_) writeDescriptors();
  begin();
  vkCmdResetQueryPool(cmd_, queries_, 0, 2);
  vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_NONE, queries_, 0);
  constexpr VkPipelineStageFlags2 kBuild = VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
  constexpr VkAccessFlags2 kBuildAccess = VK_ACCESS_2_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_2_ACCELERATION_STRUCTURE_WRITE_BIT_KHR | VK_ACCESS_2_SHADER_READ_BIT;
  if (land) {
    vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &set_, 0, nullptr);
    const uint32_t n = uint32_t(kGrid) / 8 + 1;
    dispatch(kHeight, n, n, 0); computeBarrier(); dispatch(kHeight, n, n, 1); computeBarrier(kBuildAccess, kBuild);
    auto g = sType<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR); g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR; g.flags = VK_GEOMETRY_OPAQUE_BIT_KHR;
    auto& t = g.geometry.triangles = sType<VkAccelerationStructureGeometryTrianglesDataKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR);
    t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT; t.vertexData.deviceAddress = vertices_.address; t.vertexStride = 12; t.maxVertex = kVerts - 1; t.indexType = VK_INDEX_TYPE_UINT32; t.indexData.deviceAddress = indices_.address;
    build(land_, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, g, uint32_t(kGrid) * kGrid * 2, false);
  }
  if (solids) {
    auto* box = static_cast<VkAabbPositionsKHR*>(boxes_.map);
    for (size_t i = 0; i < groups.size(); ++i) box[i] = {groups[i].lo.x, groups[i].lo.y, groups[i].lo.z, groups[i].hi.x, groups[i].hi.y, groups[i].hi.z};
    if (groups.empty()) box[0] = {0, 0, 0, 0, 0, 0};
    auto g = sType<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR); g.geometryType = VK_GEOMETRY_TYPE_AABBS_KHR; g.flags = VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;
    g.geometry.aabbs = sType<VkAccelerationStructureGeometryAabbsDataKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_AABBS_DATA_KHR); g.geometry.aabbs.data.deviceAddress = boxes_.address; g.geometry.aabbs.stride = sizeof(VkAabbPositionsKHR);
    build(solids_, VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR, g, std::max(1u, uint32_t(groups.size())), true);
  }
  computeBarrier(kBuildAccess, kBuild);
  auto* inst = static_cast<VkAccelerationStructureInstanceKHR*>(instances_.map);
  for (int i = 0; i < 2; ++i) {
    VkAccelerationStructureInstanceKHR v{};
    v.transform.matrix[0][0] = v.transform.matrix[1][1] = v.transform.matrix[2][2] = 1;
    v.mask = i == 0 ? (s.ter.enabled ? 1u : 0u) : (groups.empty() ? 0u : 2u);
    v.accelerationStructureReference = i == 0 ? land_.address : solids_.address;
    inst[i] = v;
  }
  auto g = sType<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR); g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
  g.geometry.instances = sType<VkAccelerationStructureGeometryInstancesDataKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR); g.geometry.instances.data.deviceAddress = instances_.address;
  build(scene_, VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR, g, 2, false);
  computeBarrier(kBuildAccess, kBuild);
  vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, 1);
  submit();
  if (land) timing.terrain = stamp(0, 1);
  if (!built_) writeDescriptors();
  terrain_ = s.ter; solidsKey_ = std::move(key); built_ = true;
}

float Renderer::stamp(int from, int to) const {
  uint64_t t[2] = {};
  for (int i = 0; i < 2; ++i) vkGetQueryPoolResults(device_, queries_, uint32_t(i ? to : from), 1, 8, &t[i], 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
  return float(t[1] - t[0]) * tick_;
}

void Renderer::trace(const Scene& s, int w, int h, float time, int aa, int accumulate) {
  resize(w, h);
  setScene(s);
  auto fract = [](float x) { return x - std::floor(x); };
  Frame f = makeFrame(s, w, h, time);
  f.groups = groupCount_; f.grid = kGrid; f.aa = aa; f.sample_ = std::max(accumulate, 0);
  f.jx = accumulate >= 0 ? fract(.5f + float(accumulate) * .7548776662f) : .5f; f.jy = accumulate >= 0 ? fract(.5f + float(accumulate) * .5698402910f) : .5f;
  std::memcpy(frame_.map, &f, sizeof f);
  const uint32_t gx = uint32_t(w + 7) / 8, gy = uint32_t(h + 7) / 8;
  begin();
  vkCmdBindDescriptorSets(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1, &set_, 0, nullptr);
  vkCmdResetQueryPool(cmd_, queries_, 0, 3);
  vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, 0);
  dispatch(accumulate >= 0 ? kAccumulate : kTrace, gx, gy);
  if (aa > 0 && accumulate < 0) {
    const uint32_t reset[4] = {0, 1, 1, 0};
    vkCmdUpdateBuffer(cmd_, edges_.handle, 0, sizeof reset, reset);
    computeBarrier(0, VK_PIPELINE_STAGE_2_TRANSFER_BIT);
    dispatch(kEdges, gx, gy);
    computeBarrier(VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT, VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT);
    vkCmdBindPipeline(cmd_, VK_PIPELINE_BIND_POINT_COMPUTE, pipes_[kRefine]);
    vkCmdDispatchIndirect(cmd_, edges_.handle, 0);
  }
  computeBarrier();
  vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, 1);
  const int rows = (h + kBlock - 1) / kBlock, last = (w + 2 * h) / kBlock + rows;
  for (int d = 0; d <= last; ++d) {  // block wavefront; J is visited only where its skewed span meets the image
    int j0 = rows, j1 = -1;
    for (int j = 0; j < rows; ++j) {
      const int u0 = (d - j) * kBlock;
      if (d < j || u0 + kBlock <= 2 * j * kBlock || u0 >= w + 2 * (j + 1) * kBlock) continue;
      j0 = std::min(j0, j); j1 = j;
    }
    if (j1 < j0) continue;
    dispatch(kDither, uint32_t(j1 - j0 + 1), 1, d, j0);
    computeBarrier();
  }
  vkCmdWriteTimestamp2(cmd_, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries_, 2);
  submit();
  timing.rt = stamp(0, 1); timing.dither = stamp(1, 2);
}

const std::vector<uint16_t>& Renderer::readback() {
  begin();
  transition(result_.handle, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
  VkBufferImageCopy c{}; c.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}; c.imageExtent = {uint32_t(width), uint32_t(height), 1};
  vkCmdCopyImageToBuffer(cmd_, result_.handle, VK_IMAGE_LAYOUT_GENERAL, read_.handle, 1, &c);
  auto b = sType<VkMemoryBarrier2>(VK_STRUCTURE_TYPE_MEMORY_BARRIER_2); b.srcStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT; b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT; b.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT; b.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
  auto d = sType<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO); d.memoryBarrierCount = 1; d.pMemoryBarriers = &b;
  vkCmdPipelineBarrier2(cmd_, &d);
  submit();
  pixels_.resize(size_t(width) * size_t(height));
  std::memcpy(pixels_.data(), read_.map, pixels_.size() * 2);
  return pixels_;
}
const std::vector<uint16_t>& Renderer::render(const Scene& s, int w, int h, float time, int aa, int accumulate) { trace(s, w, h, time, aa, accumulate); return readback(); }

float Renderer::heightAt(float x, float z) const {
  if (!built_ || !terrain_.enabled) return -1e9f;
  const float g = float(kGrid) / terrain_.size, u = (x + terrain_.size * .5f) * g, v = (z + terrain_.size * .5f) * g;
  if (u < 0 || v < 0 || u >= float(kGrid) || v >= float(kGrid)) return terrain_.base;
  const float* p = static_cast<const float*>(heights_.map) + int(v) * (kGrid + 1) + int(u);
  return std::max({p[0], p[1], p[kGrid + 1], p[kGrid + 2]});
}

// --- presentation ------------------------------------------------------------------------------------
void Renderer::createSwapchain() {
  vkDeviceWaitIdle(device_);
  VkSurfaceCapabilitiesKHR caps; check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu_, surface_, &caps), "surface capabilities");
  uint32_t n = 0; vkGetPhysicalDeviceSurfaceFormatsKHR(gpu_, surface_, &n, nullptr);
  std::vector<VkSurfaceFormatKHR> formats(n); vkGetPhysicalDeviceSurfaceFormatsKHR(gpu_, surface_, &n, formats.data());
  VkSurfaceFormatKHR format = formats.at(0);
  for (const auto& f : formats) if (f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) { format = f; break; }
  bgra_ = format.format == VK_FORMAT_B8G8R8A8_UNORM;
  extent_ = caps.currentExtent;
  if (extent_.width == ~0u) { int w, h; glfwGetFramebufferSize(window_, &w, &h); extent_ = {std::clamp(uint32_t(w), caps.minImageExtent.width, caps.maxImageExtent.width), std::clamp(uint32_t(h), caps.minImageExtent.height, caps.maxImageExtent.height)}; }
  if (!extent_.width || !extent_.height) return;
  minImages_ = std::max(2u, caps.minImageCount);
  auto ci = sType<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
  ci.surface = surface_; ci.minImageCount = caps.maxImageCount ? std::min(minImages_ + 1, caps.maxImageCount) : minImages_ + 1; ci.imageFormat = format.format; ci.imageColorSpace = format.colorSpace; ci.imageExtent = extent_; ci.imageArrayLayers = 1;
  ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT); ci.preTransform = caps.currentTransform;
  ci.compositeAlpha = caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
  ci.presentMode = VK_PRESENT_MODE_FIFO_KHR; ci.clipped = VK_TRUE; ci.oldSwapchain = swapchain_;
  VkSwapchainKHR next; check(vkCreateSwapchainKHR(device_, &ci, nullptr, &next), "swapchain");
  for (VkImageView v : views_) vkDestroyImageView(device_, v, nullptr);
  for (VkSemaphore s : finished_) vkDestroySemaphore(device_, s, nullptr);
  vkDestroySwapchainKHR(device_, swapchain_, nullptr);
  swapchain_ = next;
  vkGetSwapchainImagesKHR(device_, swapchain_, &n, nullptr); targets_.resize(n); vkGetSwapchainImagesKHR(device_, swapchain_, &n, targets_.data());
  views_.resize(n); finished_.resize(n);
  const auto si = sType<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
  if (!acquired_) check(vkCreateSemaphore(device_, &si, nullptr, &acquired_), "semaphore");
  for (uint32_t i = 0; i < n; ++i) {
    check(vkCreateSemaphore(device_, &si, nullptr, &finished_[i]), "semaphore");
    auto vi = sType<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO); vi.image = targets_[i]; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = format.format; vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    check(vkCreateImageView(device_, &vi, nullptr, &views_[i]), "swapchain view");
  }
  if (!ui_) {
    ImGui_ImplGlfw_InitForVulkan(window_, true);
    ImGui_ImplVulkan_InitInfo ii{};
    ii.ApiVersion = VK_API_VERSION_1_3; ii.Instance = instance_; ii.PhysicalDevice = gpu_; ii.Device = device_; ii.QueueFamily = family_; ii.Queue = queue_; ii.DescriptorPoolSize = 64; ii.MinImageCount = minImages_; ii.ImageCount = n; ii.UseDynamicRendering = true;
    ii.PipelineInfoMain.PipelineRenderingCreateInfo = sType<VkPipelineRenderingCreateInfoKHR>(VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR);
    ii.PipelineInfoMain.PipelineRenderingCreateInfo.colorAttachmentCount = 1; ii.PipelineInfoMain.PipelineRenderingCreateInfo.pColorAttachmentFormats = &format.format;
    if (!ImGui_ImplVulkan_Init(&ii)) fail("ImGui Vulkan backend");
    ui_ = true;
  }
}

void Renderer::present(ImDrawData* ui, bool showImage, std::vector<uint8_t>* capture) {
  int fw, fh; glfwGetFramebufferSize(window_, &fw, &fh);
  if (!swapchain_ || uint32_t(fw) != extent_.width || uint32_t(fh) != extent_.height) createSwapchain();
  if (!swapchain_) return;
  uint32_t i = 0;
  const VkResult got = vkAcquireNextImageKHR(device_, swapchain_, ~0ull, acquired_, VK_NULL_HANDLE, &i);
  if (got == VK_ERROR_OUT_OF_DATE_KHR) { createSwapchain(); return; }
  check(got, "acquire");
  begin();
  transition(targets_[i], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
  const VkImageSubresourceLayers sub{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
  if (showImage) {
    transition(result_.handle, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
    VkImageCopy c{}; c.srcSubresource = c.dstSubresource = sub; c.extent = {uint32_t(width), uint32_t(height), 1};
    vkCmdCopyImage(cmd_, result_.handle, VK_IMAGE_LAYOUT_GENERAL, rgb565_.handle, VK_IMAGE_LAYOUT_GENERAL, 1, &c);  // R16_UINT -> R5G6B5, bit-exact
    transition(rgb565_.handle, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_GENERAL);
  }
  VkImageBlit b{}; b.srcSubresource = b.dstSubresource = sub; b.srcOffsets[1] = {width, height, 1}; b.dstOffsets[1] = {int(extent_.width), int(extent_.height), 1};
  const bool shrink = width > int(extent_.width);
  vkCmdBlitImage(cmd_, rgb565_.handle, VK_IMAGE_LAYOUT_GENERAL, targets_[i], VK_IMAGE_LAYOUT_GENERAL, 1, &b, shrink ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
  transition(targets_[i], VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
  auto at = sType<VkRenderingAttachmentInfo>(VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO); at.imageView = views_[i]; at.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; at.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD; at.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  auto ri = sType<VkRenderingInfo>(VK_STRUCTURE_TYPE_RENDERING_INFO); ri.renderArea.extent = extent_; ri.layerCount = 1; ri.colorAttachmentCount = 1; ri.pColorAttachments = &at;
  vkCmdBeginRendering(cmd_, &ri); ImGui_ImplVulkan_RenderDrawData(ui, cmd_); vkCmdEndRendering(cmd_);
  Buffer shot;
  VkImageLayout layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  if (capture) {
    shot = buffer(VkDeviceSize(extent_.width) * extent_.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, kHost);
    transition(targets_[i], layout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL); layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkBufferImageCopy c{}; c.imageSubresource = sub; c.imageExtent = {extent_.width, extent_.height, 1};
    vkCmdCopyImageToBuffer(cmd_, targets_[i], layout, shot.handle, 1, &c);
  }
  transition(targets_[i], layout, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
  submit(acquired_, finished_[i]);
  if (capture) { capture->resize(size_t(shot.size)); std::memcpy(capture->data(), shot.map, size_t(shot.size)); destroy(shot); if (bgra_) for (size_t p = 0; p < capture->size(); p += 4) std::swap((*capture)[p], (*capture)[p + 2]); }
  auto pi = sType<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR); pi.waitSemaphoreCount = 1; pi.pWaitSemaphores = &finished_[i]; pi.swapchainCount = 1; pi.pSwapchains = &swapchain_; pi.pImageIndices = &i;
  const VkResult shown = vkQueuePresentKHR(queue_, &pi);
  if (shown == VK_ERROR_OUT_OF_DATE_KHR || shown == VK_SUBOPTIMAL_KHR) createSwapchain(); else check(shown, "present");
}

Renderer::~Renderer() {
  vkDeviceWaitIdle(device_);
  if (ui_) { ImGui_ImplVulkan_Shutdown(); ImGui_ImplGlfw_Shutdown(); }
  for (Accel* a : {&land_, &solids_, &scene_}) destroy(*a);
  for (Buffer* b : {&frame_, &prims_, &groups_, &mats_, &heights_, &vertices_, &indices_, &boxes_, &instances_, &edges_, &noise_, &carry_, &line_, &read_}) destroy(*b);
  for (Image* m : {&gradient_, &color_, &accum_, &result_, &rgb565_}) destroy(*m);
  for (VkImageView v : views_) vkDestroyImageView(device_, v, nullptr);
  for (VkSemaphore s : finished_) vkDestroySemaphore(device_, s, nullptr);
  vkDestroySemaphore(device_, acquired_, nullptr);
  if (swapchain_) vkDestroySwapchainKHR(device_, swapchain_, nullptr);
  for (VkPipeline p : pipes_) vkDestroyPipeline(device_, p, nullptr);
  vkDestroyPipelineLayout(device_, layout_, nullptr); vkDestroyDescriptorPool(device_, descriptors_, nullptr); vkDestroyDescriptorSetLayout(device_, setLayout_, nullptr); vkDestroySampler(device_, sampler_, nullptr);
  vkDestroyQueryPool(device_, queries_, nullptr); vkDestroyFence(device_, fence_, nullptr); vkDestroyCommandPool(device_, pool_, nullptr);
  vkDestroyDevice(device_, nullptr);
  if (surface_) vkDestroySurfaceKHR(instance_, surface_, nullptr);
  if (messenger_) reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance_, "vkDestroyDebugUtilsMessengerEXT"))(instance_, messenger_, nullptr);
  vkDestroyInstance(instance_, nullptr);
}
