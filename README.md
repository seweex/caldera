![Caldera](assets/banner.jpeg)

# Caldera

**Caldera** is a render graph library for Vulkan written in C++23. It handles pass dependencies, resource versioning, synchronization barriers, and transient memory allocation without hiding Vulkan's explicit model.

## ✨ Key Features

* **Declarative API:** Define passes and resource accesses (`read`, `write`, `read_write`) via `GraphDeclarator` and `PassDeclarator`.
* **SSA Resource Versioning:** Tracks resource states using immutable versions (`ImageVersion`, `BufferVersion`), preventing data hazards and enforcing a single-writer rule per version.
* **Transient & Persistent Resources:**
  * **Transient:** Declared inside the graph and allocated/managed automatically via [Vulkan Memory Allocator (VMA)](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator).
  * **Persistent:** External Vulkan handles (swapchain images, UBOs, etc.) mapped via `ResourceMap` and tracked across frames via `ResourceStateManager`.
* **Automatic Synchronization:** Generates `vk::ImageMemoryBarrier2` and `vk::BufferMemoryBarrier2` barriers, layout transitions, and queue family ownership transfers across Graphics, Compute, and Transfer queues.
* **Swapchain & Multi-Queue Helpers:** `GraphProperties` calculates exact semaphore sync points (`find_image_acquire_sync_point`, `find_render_finished_sync_point`) and pass counts per queue family.
* **Zero-Allocation Frame Loop:** Reuses scratch buffers across frames via `ExecutionMemory`, avoiding dynamic allocations during recording.
* **Debug & Safety Checks:**
  * Asserts if a pass tries to access an undeclared resource through `ResourceMap`.
  * Injects `VK_EXT_debug_utils` pass labels when `GraphExecutor::enable_debug_labels()` is enabled.
* **Modern C++23:** Uses `std::expected`, `std::span`, `std::flat_map`, concepts, and `<=>`. No exceptions or RTTI required.

## Table of Contents

- [Features](#-key-features)
- [Architecture Overview](#-architecture-overview)
  - [Core Components](#core-components)
- [Requirements & Installation](#-requirements--installation)
  - [Requirements](#requirements)
  - [Building & Installation](#building--installation)
- [Quick Start](#-quick-start)
  - [Declaration](#1-declaring-a-render-graph)
  - [Sync Points](#2-inspecting-sync-points)
  - [Executing](#3-executing-the-graph-in-the-frame-loop)
- [Safety & Design Guarantees](#-safety--design-guarantees)
- [Roadmap](#-roadmap)
- [License](#license)

## 🏗️ Architecture Overview

Caldera separates rendering into three stages: **Declaration**, **Compilation**, and **Execution**.

```
┌───────────────────┐     extract()      ┌─────────────┐
│  GraphDeclarator  │ ─────────────────► │   GraphIR   │
└───────────────────┘                    └──────┬──────┘
                                                │ RenderGraph::create()
                                                ▼
┌───────────────────┐     execute()      ┌─────────────┐
│   GraphExecutor   │ ◄───────────────── │ RenderGraph │
└─────────┬─────────┘                    └─────────────┘
          │
          ▼
┌───────────────────┐
│ SubmittableGraph  │ ──► vkQueueSubmit2(...)
└───────────────────┘
```

### Core Components

| Component | Role |
| :--- | :--- |
| **`GraphDeclarator`** | Builds the intermediate representation (`GraphIR`), declares transient resources, and registers passes with optional typed `UserData`. |
| **`PassDeclarator`** | Passed to each pass's setup callback to declare resource reads/writes and request transient `vk::ImageView` handles. |
| **`RenderGraph`** | Compiles `GraphIR`, resolves pass order and barriers, and allocates transient resources via VMA. |
| **`GraphProperties`** | Queries compiled graph info: pass counts per queue family and swapchain semaphore sync points. |
| **`ResourceMap`** | Maps external `vk::Image`, `vk::Buffer`, and `vk::ImageView` handles to graph IDs and restricts pass access to declared resources only. |
| **`ResourceStateManager`** | Stores last known layouts, stages, and access masks of persistent resources across frames. |
| **`CommandBufferDistributor`** | Supplies pre-allocated `vk::CommandBuffer` handles per queue family to the executor without calling Vulkan reset functions. |
| **`UserContext`** | Non-owning, RTTI-free container holding references to `ResourceMap`, `ResourceStateManager`, `CommandBufferDistributor`, and custom user structs. |
| **`GraphExecutor`** | Records barriers, debug labels, and pass callbacks into command buffers using `ExecutionMemory`, returning a `SubmittableGraph`. |

## 📋 Requirements & Installation

### Requirements
* **Compiler:** C++23 support (GCC 14+, Clang 18+, or MSVC 19.40+ with `<flat_map>` and `<expected>`)
* **Build System:** CMake 3.25+
* **Dependencies:**
  * [Vulkan SDK 1.3+](https://vulkan.lunarg.com/) (`Vulkan-Hpp` & `VK_KHR_synchronization2`)
  * [Vulkan Memory Allocator (VMA)](https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator)
* **Optional (Documentation):**
  * [Doxygen](https://www.doxygen.nl/) (external package)
  * [doxygen-awesome-css](https://github.com/jothepro/doxygen-awesome-css) (included as a git submodule)

### Building & Installation

1. **Clone the repository** (with `--recursive` if you plan to build the docs):
   ```bash
   git clone --recursive https://github.com/your-username/caldera.git
   cd caldera
   ```
   *(If cloned without `--recursive`, run `git submodule update --init --recursive` to fetch `doxygen-awesome-css`.)*

2. **Configure and build with CMake:**
   ```bash
   cmake -B build -DCMAKE_BUILD_TYPE=Release
   cmake --build build
   ```

3. **Build documentation (Optional):**
   Ensure `doxygen` is installed on your system and the `doxygen-awesome-css` submodule is initialized:
   ```bash
   cmake -B build -DCALDERA_BUILD_DOCS=ON
   cmake --build build --target caldera-docs
   ```

## 🚀 Quick Start

### 1. Declaring a Render Graph

```cpp
#include <caldera/caldera.hpp>

// 1. Register persistent external resources (e.g., Swapchain image)
caldera::ResourceMap resourceMap;
caldera::ImageID swapchainID = resourceMap.map(swapchainImage);
caldera::ImageViewID swapchainViewID = resourceMap.map(swapchainID, swapchainImageView);

// 2. Describe the Render Graph
caldera::GraphDeclarator declarator;

caldera::ImageID depthID = declarator.transient_image({
    .format = vk::Format::eD32Sfloat,
    .extent = {1920, 1080, 1},
    .samples = vk::SampleCountFlagBits::e1
});

struct GeometryPassData {
    caldera::ImageViewID depthView;
    caldera::ImageVersion colorOut;
};

declarator.add_pass<GeometryPassData>(
    "GeometryPass",
    caldera::FamilyType::eGraphics,
    // Setup phase: runs immediately to declare dependencies
    [&](caldera::PassDeclarator& pass, GeometryPassData& data) {
        data.depthView = pass.request_image_view(depthID, {
            .aspectMask = vk::ImageAspectFlagBits::eDepth
        });

        pass.write(depthID, caldera::ImageUsage::eDepthStencilAttachment);
        data.colorOut = pass.write(swapchainID, caldera::ImageUsage::eColorAttachment);
    },
    // Execution phase: runs during GraphExecutor::execute()
    [&](vk::CommandBuffer cmd, caldera::ResourceMap const& resources, GeometryPassData& data) {
        vk::ImageView colorView = resources.at(swapchainViewID);
        vk::ImageView depthView = resources.at(data.depthView);

        // Begin dynamic rendering & record draw calls...
    }
);

// 3. Compile the graph
caldera::FamilyNumbers families{
    .graphics = graphicsQueueFamilyIndex,
    .compute  = computeQueueFamilyIndex,
    .transfer = transferQueueFamilyIndex
};

auto graphResult = caldera::RenderGraph::create(device, vmaAllocator, families, std::move(declarator).extract());
if (!graphResult) {
    // Handle vk::Result error
}
caldera::RenderGraph renderGraph = std::move(*graphResult);
```

### 2. Inspecting Sync Points

```cpp
#include <caldera/caldera.hpp>

caldera::GraphProperties props(renderGraph);
auto acquireSync = props.find_image_acquire_sync_point(swapchainID);
auto presentSync = props.find_render_finished_sync_point(swapchainID);
```

### 3. Executing the Graph in the Frame Loop

```cpp
#include <caldera/caldera.hpp>

caldera::ResourceStateManager stateManager;
caldera::CommandBufferDistributor cmdDistributor;
caldera::ExecutionMemory execMemory;

caldera::UserContext context;
context.assign<caldera::ResourceMap>(resourceMap);
context.assign<caldera::ResourceStateManager>(stateManager);
context.assign<caldera::CommandBufferDistributor>(cmdDistributor);

caldera::GraphExecutor executor;
executor.enable_debug_labels(); // Optional: injects pass names into RenderDoc/NSight

// --- Per-Frame Loop ---
void render_frame() {
    // Update external handles for the current swapchain image
    resourceMap.map(swapchainID, currentSwapchainImage);
    resourceMap.map(swapchainViewID, currentSwapchainView);

    // Supply fresh command buffers for this frame
    cmdDistributor.reset_all();
    cmdDistributor.feed(graphicsQueueFamilyIndex, frameCommandBuffers);

    // Record barriers and pass callbacks (zero allocations after warmup)
    auto submittable = executor.execute(renderGraph, context, execMemory);
    if (!submittable) {
        // Handle vk::Result error
        return;
    }

    // Submit recorded command batches from *submittable to vk::Queue...
}
```

## 🔒 Safety & Design Guarantees

1. **Resource Access Isolation:** Calling `ResourceMap::at()` inside a pass callback on any resource or view not declared in that pass's setup triggers an assertion failure.
2. **Single-Writer SSA Rule:** A resource version (`ImageVersion` / `BufferVersion`) can be read multiple times, but overwritten (`write` / `read_write`) only once.
3. **Explicit Lifetime Management:** `ExecutionMemory` owns the backing storage for `SubmittableGraph`. Reusing `ExecutionMemory` on the next frame invalidates the previous `SubmittableGraph`.

## 🗺️ Roadmap

* [ ] Transient memory aliasing in VMA for non-overlapping resource lifetimes
* [ ] Automatic dead-pass culling
* [ ] Subresource-level tracking (per-mip and per-array-layer transitions)
* [ ] Async compute overlap heuristics and timeline semaphore generation
* [ ] GraphViz (`.dot`) export for visualizing compiled passes and barriers

## 📄 License

This project is licensed under the **Apache License 2.0**. See the [LICENSE](LICENSE) file for details.