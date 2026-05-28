/**************************************************************************/
/*  d3d11_vulkan_bridge.h                                                 */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/**************************************************************************/

#pragma once

#ifdef WINDOWS_ENABLED

#include "core/object/ref_counted.h"
#include "servers/rendering/rendering_device.h"

#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <mfidl.h>
#include <wrl/client.h>

template <typename T>
using ComPtr = Microsoft::WRL::ComPtr<T>;

// Zero-copy D3D11<->Vulkan plumbing for the MediaFoundation backend.
//
// Hardware MFTs in WMF decode NV12 frames into ID3D11Texture2D surfaces
// when the source reader has an IMFDXGIDeviceManager bound to it. Those
// textures can be re-opened in Vulkan via DXGI shared NT handles and the
// VK_KHR_external_memory_win32 extension, giving us a VkImage that points
// at the same GPU memory the decoder wrote into — zero CPU staging copies
// per frame (required for 8K @ many streams, see feedback_video-perf-8k).
//
// This is the host side of the bridge: builds the D3D11 device that
// matches Godot's Vulkan physical-device LUID (so the import works
// without going through system RAM), wraps it in an IMFDXGIDeviceManager,
// and exposes the manager pointer + ID3D11Device to the WMF reader and
// later to the texture-export path.
// One pool slot. WMF's MFT outputs into a private texture array that we
// cannot directly share with Vulkan (the array is allocated without
// D3D11_RESOURCE_MISC_SHARED_NTHANDLE, which CreateSharedHandle requires).
// Instead we pre-allocate a small pool of our own shareable destination
// textures, GPU-copy each MFT subresource into the next pool slot via
// ID3D11DeviceContext::CopySubresourceRegion, and hand the slot's
// pre-imported VkImage RID to the renderer. One GPU-to-GPU copy per
// frame; zero CPU staging, zero PCIe round-trips.
//
// TODO(true-zero-copy): with MF_SA_D3D11_SHARED on the output stream,
// the MFT itself allocates a MISC_SHARED_KEYEDMUTEX array we can import
// once via D3D11_TEXTURE_KMT_BIT and expose per-layer slices, killing
// the per-frame copy. Tracked separately.
struct PoolSlot {
	ComPtr<ID3D11Texture2D> d3d11_tex; // Shareable destination texture.
	HANDLE shared_handle = nullptr; // NT handle to the destination.
	uint64_t vk_image = 0;
	uint64_t vk_memory = 0;
	RID rd_texture;
};

class D3D11VulkanBridge : public RefCounted {
	GDCLASS(D3D11VulkanBridge, RefCounted);

	ComPtr<ID3D11Device> d3d11_device;
	ComPtr<ID3D11DeviceContext> d3d11_context;
	ComPtr<IMFDXGIDeviceManager> mf_dxgi_manager;
	UINT mf_reset_token = 0;

	bool external_memory_win32_supported = false;

	// Vulkan handles captured once on init; reused for every import.
	void *vk_device = nullptr; // VkDevice (opaque to Godot core).
	void *vk_physical_device = nullptr; // VkPhysicalDevice.

	// Dynamically resolved KHR_external_memory_win32 entry points so the
	// module doesn't pin a link-time dep on vulkan-1.dll.
	void *pfn_get_memory_win32_props = nullptr; // PFN_vkGetMemoryWin32HandlePropertiesKHR
	void *pfn_get_image_memory_reqs2 = nullptr; // PFN_vkGetImageMemoryRequirements2

	enum { POOL_SIZE = 3 };
	PoolSlot pool[POOL_SIZE];
	uint32_t pool_next = 0;
	uint32_t pool_width = 0;
	uint32_t pool_height = 0;

	bool _ensure_pool(uint32_t p_width, uint32_t p_height);
	bool _import_slot_into_vulkan(PoolSlot &r_slot, uint32_t p_width, uint32_t p_height);

public:
	// One-shot initialization. Queries Godot's RD for the Vulkan physical
	// device's LUID, enumerates DXGI adapters to find the matching one, and
	// creates a D3D11 device on it. Returns OK on success or
	// ERR_UNAVAILABLE when the host can't support zero-copy.
	Error init();

	bool is_available() const { return mf_dxgi_manager.Get() != nullptr; }
	IMFDXGIDeviceManager *get_mf_manager() const { return mf_dxgi_manager.Get(); }
	ID3D11Device *get_d3d11_device() const { return d3d11_device.Get(); }

	// Copy an NV12 subresource from a WMF-produced texture array into the
	// next pool slot's shareable destination, return the Vulkan RID that
	// aliases that destination. Pool is lazy-initialized on the first call
	// from dimensions read off the source texture.
	// Returns an invalid RID on failure — caller falls back to CPU staging.
	RID copy_and_import(ID3D11Texture2D *p_src, UINT p_src_subresource);

	// Tear down the pool (called from destructor).
	void drop_pool();

	~D3D11VulkanBridge();
};

#endif // WINDOWS_ENABLED
