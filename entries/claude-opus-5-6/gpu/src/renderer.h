#pragma once
#include <vulkan/vulkan.h>
#include <cstdint>
#include <vector>
#include "scene.h"

struct GLFWwindow;
struct ImDrawData;
struct Timing { float terrain = 0, rt = 0, dither = 0; };
inline constexpr int kGrid = 1024;  // terrain cells per side (two triangles each)

class Renderer {
 public:
  Renderer(GLFWwindow* window, bool validation);
  ~Renderer();
  Renderer(const Renderer&) = delete;
  Renderer& operator=(const Renderer&) = delete;

  void setScene(const Scene&);  // synthesises terrain and rebuilds acceleration structures when they changed
  // aa = extra samples on edge pixels (0: off). accumulate >= 0: progressive full-frame sample index.
  const std::vector<uint16_t>& render(const Scene&, int w, int h, float time, int aa, int accumulate = -1);
  void trace(const Scene&, int w, int h, float time, int aa, int accumulate = -1);
  const std::vector<uint16_t>& readback();
  void present(ImDrawData*, bool showImage, std::vector<uint8_t>* capture = nullptr);  // capture: RGBA window contents
  float heightAt(float x, float z) const;
  Timing timing;
  char device[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE] = "";
  int width = 0, height = 0;

 private:
  struct Buffer { VkBuffer handle = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; void* map = nullptr; VkDeviceAddress address = 0; VkDeviceSize size = 0; };
  struct Image { VkImage handle = VK_NULL_HANDLE; VkDeviceMemory memory = VK_NULL_HANDLE; VkImageView view = VK_NULL_HANDLE; };
  struct Accel { VkAccelerationStructureKHR handle = VK_NULL_HANDLE; Buffer storage, scratch; VkDeviceAddress address = 0; };
  enum Pipe { kTrace, kRefine, kAccumulate, kHeight, kEdges, kDither, kPipes };

  void createDevice(bool validation);
  void createPipelines();
  uint32_t memoryType(uint32_t bits, VkMemoryPropertyFlags) const;
  Buffer buffer(VkDeviceSize, VkBufferUsageFlags, VkMemoryPropertyFlags);
  Image image(VkFormat, int w, int h, VkImageUsageFlags);
  void destroy(Buffer&);
  void destroy(Image&);
  void destroy(Accel&);
  void resize(int w, int h);
  void writeDescriptors();
  void begin();
  void submit(VkSemaphore wait = VK_NULL_HANDLE, VkSemaphore signal = VK_NULL_HANDLE);
  void computeBarrier(VkAccessFlags2 extra = 0, VkPipelineStageFlags2 stage = 0);
  void transition(VkImage, VkImageLayout from, VkImageLayout to);
  void dispatch(Pipe, uint32_t x, uint32_t y, int push0 = 0, int push1 = 0);
  void build(Accel&, VkAccelerationStructureTypeKHR, const VkAccelerationStructureGeometryKHR&, uint32_t primitives, bool fastBuild);
  void createSwapchain();
  float stamp(int from, int to) const;

  GLFWwindow* window_;
  VkInstance instance_ = VK_NULL_HANDLE; VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
  VkSurfaceKHR surface_ = VK_NULL_HANDLE; VkPhysicalDevice gpu_ = VK_NULL_HANDLE; VkDevice device_ = VK_NULL_HANDLE;
  VkQueue queue_ = VK_NULL_HANDLE; uint32_t family_ = 0; float tick_ = 1; VkDeviceSize scratchAlign_ = 256;
  VkCommandPool pool_ = VK_NULL_HANDLE; VkCommandBuffer cmd_ = VK_NULL_HANDLE; VkFence fence_ = VK_NULL_HANDLE; VkQueryPool queries_ = VK_NULL_HANDLE;
  VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE; VkDescriptorPool descriptors_ = VK_NULL_HANDLE; VkDescriptorSet set_ = VK_NULL_HANDLE;
  VkPipelineLayout layout_ = VK_NULL_HANDLE; VkPipeline pipes_[kPipes] = {}; VkSampler sampler_ = VK_NULL_HANDLE;
  Buffer frame_, prims_, groups_, mats_, heights_, vertices_, indices_, boxes_, instances_, edges_, noise_, carry_, line_, read_;
  Image gradient_, color_, accum_, result_, rgb565_;
  Accel land_, solids_, scene_;
  VkSwapchainKHR swapchain_ = VK_NULL_HANDLE; VkExtent2D extent_{}; std::vector<VkImage> targets_; std::vector<VkImageView> views_; std::vector<VkSemaphore> finished_; VkSemaphore acquired_ = VK_NULL_HANDLE;
  uint32_t minImages_ = 2; bool ui_ = false, bgra_ = false;
  bool built_ = false; Terrain terrain_{}; std::vector<uint8_t> solidsKey_;
  int groupCount_ = 0;
  std::vector<uint16_t> pixels_;
  PFN_vkCreateAccelerationStructureKHR createAccel_ = nullptr; PFN_vkDestroyAccelerationStructureKHR destroyAccel_ = nullptr;
  PFN_vkCmdBuildAccelerationStructuresKHR buildAccel_ = nullptr; PFN_vkGetAccelerationStructureBuildSizesKHR accelSizes_ = nullptr;
  PFN_vkGetAccelerationStructureDeviceAddressKHR accelAddress_ = nullptr;
};
