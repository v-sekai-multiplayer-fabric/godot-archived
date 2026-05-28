/**************************************************************************/
/*  d3d11_vulkan_bridge.cpp                                               */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/**************************************************************************/

#include "d3d11_vulkan_bridge.h"

#ifdef WINDOWS_ENABLED

#include "core/error/error_macros.h"
#include "servers/rendering/rendering_device.h"
#include "servers/rendering/rendering_server.h"

#include <d3d11.h>
#include <mfapi.h>

#include "thirdparty/vulkan/include/vulkan/vulkan.h"

namespace {

// Query the Vulkan physical device's LUID via VkPhysicalDeviceIDProperties.
// This is part of core Vulkan 1.1 so no extension check needed; Godot
// targets 1.1+ already.
bool _get_vulkan_device_luid(VkPhysicalDevice phys, LUID *r_luid) {
	if (!phys) {
		return false;
	}
	VkPhysicalDeviceIDProperties id_props = {};
	id_props.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;
	VkPhysicalDeviceProperties2 props2 = {};
	props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
	props2.pNext = &id_props;

	// Resolve vkGetPhysicalDeviceProperties2 dynamically so we don't pin a
	// link-time dependency on the Vulkan loader from this module.
	HMODULE vk_dll = GetModuleHandleA("vulkan-1.dll");
	if (!vk_dll) {
		return false;
	}
	PFN_vkGetPhysicalDeviceProperties2 pfn_get_props2 =
			(PFN_vkGetPhysicalDeviceProperties2)GetProcAddress(vk_dll, "vkGetPhysicalDeviceProperties2");
	if (!pfn_get_props2) {
		return false;
	}
	pfn_get_props2(phys, &props2);

	if (!id_props.deviceLUIDValid) {
		return false;
	}
	memcpy(r_luid, id_props.deviceLUID, sizeof(LUID));
	return true;
}

ComPtr<IDXGIAdapter1> _find_dxgi_adapter_by_luid(LUID p_luid) {
	ComPtr<IDXGIFactory4> factory;
	if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
		return nullptr;
	}
	ComPtr<IDXGIAdapter1> adapter;
	if (SUCCEEDED(factory->EnumAdapterByLuid(p_luid, IID_PPV_ARGS(&adapter)))) {
		return adapter;
	}
	return nullptr;
}

} // namespace

Error D3D11VulkanBridge::init() {
	if (mf_dxgi_manager) {
		return OK; // Already set up.
	}

	RenderingDevice *rd = RenderingServer::get_singleton()
			? RenderingServer::get_singleton()->get_rendering_device()
			: nullptr;
	if (!rd) {
		return ERR_UNAVAILABLE;
	}

	VkPhysicalDevice phys = reinterpret_cast<VkPhysicalDevice>(
			rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_VULKAN_PHYSICAL_DEVICE));
	VkDevice device = reinterpret_cast<VkDevice>(
			rd->get_driver_resource(RenderingDevice::DRIVER_RESOURCE_VULKAN_DEVICE));
	if (!phys || !device) {
		// Not a Vulkan RD (D3D12 / Metal / Compatibility) — bridge not applicable.
		return ERR_UNAVAILABLE;
	}
	vk_physical_device = phys;
	vk_device = device;

	// Resolve the KHR_external_memory_win32 device entry points up front.
	// Failure here means the device wasn't created with the extension and
	// the bridge can't import textures (we'll still bring up the D3D11
	// device + MF manager — the WMF reader still benefits from hardware
	// MFTs, just minus the zero-copy import).
	HMODULE vk_dll = GetModuleHandleA("vulkan-1.dll");
	if (vk_dll) {
		PFN_vkGetDeviceProcAddr pfn_get_dev_proc =
				(PFN_vkGetDeviceProcAddr)GetProcAddress(vk_dll, "vkGetDeviceProcAddr");
		if (pfn_get_dev_proc) {
			pfn_get_memory_win32_props = (void *)pfn_get_dev_proc(device, "vkGetMemoryWin32HandlePropertiesKHR");
			pfn_get_image_memory_reqs2 = (void *)pfn_get_dev_proc(device, "vkGetImageMemoryRequirements2");
		}
	}

	LUID vulkan_luid;
	if (!_get_vulkan_device_luid(phys, &vulkan_luid)) {
		print_verbose("d3d11_vulkan_bridge: Vulkan physical device has no LUID; can't match a D3D11 adapter.");
		return ERR_UNAVAILABLE;
	}

	ComPtr<IDXGIAdapter1> adapter = _find_dxgi_adapter_by_luid(vulkan_luid);
	if (!adapter) {
		print_verbose("d3d11_vulkan_bridge: no DXGI adapter matches the Vulkan device LUID.");
		return ERR_UNAVAILABLE;
	}

	UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
	const D3D_FEATURE_LEVEL levels[] = {
		D3D_FEATURE_LEVEL_11_1,
		D3D_FEATURE_LEVEL_11_0,
	};
	D3D_FEATURE_LEVEL selected_level;
	HRESULT hr = D3D11CreateDevice(
			adapter.Get(),
			D3D_DRIVER_TYPE_UNKNOWN, // Driver type ignored when adapter is provided.
			nullptr,
			flags,
			levels, ARRAYSIZE(levels),
			D3D11_SDK_VERSION,
			&d3d11_device,
			&selected_level,
			&d3d11_context);
	if (FAILED(hr)) {
		ERR_PRINT(vformat("d3d11_vulkan_bridge: D3D11CreateDevice failed (0x%08x).", uint32_t(hr)));
		return ERR_CANT_CREATE;
	}

	// Multithread protect: MF and our Vulkan upload path can touch the
	// device from different threads.
	ComPtr<ID3D10Multithread> mt;
	if (SUCCEEDED(d3d11_device.As(&mt))) {
		mt->SetMultithreadProtected(TRUE);
	}

	hr = MFCreateDXGIDeviceManager(&mf_reset_token, &mf_dxgi_manager);
	if (FAILED(hr)) {
		d3d11_device.Reset();
		d3d11_context.Reset();
		return ERR_CANT_CREATE;
	}
	hr = mf_dxgi_manager->ResetDevice(d3d11_device.Get(), mf_reset_token);
	if (FAILED(hr)) {
		mf_dxgi_manager.Reset();
		d3d11_device.Reset();
		d3d11_context.Reset();
		return ERR_CANT_CREATE;
	}

	external_memory_win32_supported = (pfn_get_memory_win32_props != nullptr);
	return OK;
}

bool D3D11VulkanBridge::_ensure_pool(uint32_t p_width, uint32_t p_height) {
	if (pool_width == p_width && pool_height == p_height && pool[0].d3d11_tex.Get() != nullptr) {
		return true;
	}
	// Dimensions changed (or first call) — tear down the existing pool.
	drop_pool();

	for (uint32_t i = 0; i < POOL_SIZE; i++) {
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = p_width;
		desc.Height = p_height;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_NV12;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		// SHARED_NTHANDLE is what IDXGIResource1::CreateSharedHandle requires.
		// KEYEDMUTEX would be the proper cross-API sync primitive — TODO for
		// follow-up. For now we rely on natural frame timing (WMF delivers
		// frame N+1 ~16ms after we finish reading frame N).
		desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED;

		HRESULT hr = d3d11_device->CreateTexture2D(&desc, nullptr, &pool[i].d3d11_tex);
		if (FAILED(hr)) {
			drop_pool();
			return false;
		}
		if (!_import_slot_into_vulkan(pool[i], p_width, p_height)) {
			drop_pool();
			return false;
		}
	}
	pool_width = p_width;
	pool_height = p_height;
	pool_next = 0;
	return true;
}

bool D3D11VulkanBridge::_import_slot_into_vulkan(PoolSlot &r_slot, uint32_t p_width, uint32_t p_height) {
	// Open an NT handle on the destination texture so Vulkan can import it.
	ComPtr<IDXGIResource1> dxgi_res;
	if (FAILED(r_slot.d3d11_tex.As(&dxgi_res))) {
		return false;
	}
	HRESULT hr = dxgi_res->CreateSharedHandle(
			nullptr,
			DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
			nullptr,
			&r_slot.shared_handle);
	if (FAILED(hr) || !r_slot.shared_handle) {
		return false;
	}

	// Resolve Vulkan symbols for this slot's import.
	HMODULE vk_dll = GetModuleHandleA("vulkan-1.dll");
	PFN_vkGetDeviceProcAddr pfn_get_dev_proc = vk_dll
			? (PFN_vkGetDeviceProcAddr)GetProcAddress(vk_dll, "vkGetDeviceProcAddr")
			: nullptr;
	if (!pfn_get_dev_proc) {
		return false;
	}
	VkDevice dev = (VkDevice)vk_device;
	PFN_vkCreateImage pfn_create_image = (PFN_vkCreateImage)pfn_get_dev_proc(dev, "vkCreateImage");
	PFN_vkAllocateMemory pfn_alloc_memory = (PFN_vkAllocateMemory)pfn_get_dev_proc(dev, "vkAllocateMemory");
	PFN_vkBindImageMemory pfn_bind_memory = (PFN_vkBindImageMemory)pfn_get_dev_proc(dev, "vkBindImageMemory");
	PFN_vkDestroyImage pfn_destroy_image = (PFN_vkDestroyImage)pfn_get_dev_proc(dev, "vkDestroyImage");
	PFN_vkFreeMemory pfn_free_memory = (PFN_vkFreeMemory)pfn_get_dev_proc(dev, "vkFreeMemory");
	PFN_vkGetImageMemoryRequirements pfn_image_reqs = (PFN_vkGetImageMemoryRequirements)pfn_get_dev_proc(dev, "vkGetImageMemoryRequirements");
	PFN_vkGetMemoryWin32HandlePropertiesKHR pfn_handle_props =
			(PFN_vkGetMemoryWin32HandlePropertiesKHR)pfn_get_memory_win32_props;

	if (!pfn_create_image || !pfn_alloc_memory || !pfn_bind_memory ||
			!pfn_destroy_image || !pfn_free_memory ||
			!pfn_image_reqs || !pfn_handle_props) {
		return false;
	}

	VkExternalMemoryImageCreateInfo ext_image_info = {};
	ext_image_info.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO;
	ext_image_info.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;

	VkImageCreateInfo image_info = {};
	image_info.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
	image_info.pNext = &ext_image_info;
	image_info.imageType = VK_IMAGE_TYPE_2D;
	image_info.format = VK_FORMAT_G8_B8R8_2PLANE_420_UNORM; // NV12 multi-planar.
	image_info.extent.width = p_width;
	image_info.extent.height = p_height;
	image_info.extent.depth = 1;
	image_info.mipLevels = 1;
	image_info.arrayLayers = 1;
	image_info.samples = VK_SAMPLE_COUNT_1_BIT;
	image_info.tiling = VK_IMAGE_TILING_OPTIMAL;
	image_info.usage = VK_IMAGE_USAGE_SAMPLED_BIT;
	image_info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
	image_info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

	VkImage vk_image = VK_NULL_HANDLE;
	if (pfn_create_image(dev, &image_info, nullptr, &vk_image) != VK_SUCCESS) {
		return false;
	}

	VkMemoryWin32HandlePropertiesKHR handle_props = {};
	handle_props.sType = VK_STRUCTURE_TYPE_MEMORY_WIN32_HANDLE_PROPERTIES_KHR;
	if (pfn_handle_props(dev, VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT, r_slot.shared_handle, &handle_props) != VK_SUCCESS) {
		pfn_destroy_image(dev, vk_image, nullptr);
		return false;
	}

	VkMemoryRequirements mem_reqs = {};
	pfn_image_reqs(dev, vk_image, &mem_reqs);

	uint32_t allowed = mem_reqs.memoryTypeBits & handle_props.memoryTypeBits;
	uint32_t memory_type_index = 0;
	while (memory_type_index < 32 && !(allowed & (1u << memory_type_index))) {
		memory_type_index++;
	}
	if (memory_type_index >= 32) {
		pfn_destroy_image(dev, vk_image, nullptr);
		return false;
	}

	VkMemoryDedicatedAllocateInfo dedicated = {};
	dedicated.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO;
	dedicated.image = vk_image;

	VkImportMemoryWin32HandleInfoKHR import_info = {};
	import_info.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_WIN32_HANDLE_INFO_KHR;
	import_info.pNext = &dedicated;
	import_info.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_D3D11_TEXTURE_BIT;
	import_info.handle = r_slot.shared_handle;

	VkMemoryAllocateInfo alloc_info = {};
	alloc_info.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
	alloc_info.pNext = &import_info;
	alloc_info.allocationSize = mem_reqs.size;
	alloc_info.memoryTypeIndex = memory_type_index;

	VkDeviceMemory vk_memory = VK_NULL_HANDLE;
	if (pfn_alloc_memory(dev, &alloc_info, nullptr, &vk_memory) != VK_SUCCESS) {
		pfn_destroy_image(dev, vk_image, nullptr);
		return false;
	}
	if (pfn_bind_memory(dev, vk_image, vk_memory, 0) != VK_SUCCESS) {
		pfn_free_memory(dev, vk_memory, nullptr);
		pfn_destroy_image(dev, vk_image, nullptr);
		return false;
	}

	RenderingDevice *rd = RenderingServer::get_singleton()->get_rendering_device();
	RID rd_texture = rd->texture_create_from_extension(
			RenderingDevice::TEXTURE_TYPE_2D,
			RenderingDevice::DATA_FORMAT_G8_B8R8_2PLANE_420_UNORM,
			RenderingDevice::TEXTURE_SAMPLES_1,
			RenderingDevice::TEXTURE_USAGE_SAMPLING_BIT,
			(uint64_t)vk_image,
			p_width,
			p_height,
			1,
			1);

	r_slot.vk_image = (uint64_t)vk_image;
	r_slot.vk_memory = (uint64_t)vk_memory;
	r_slot.rd_texture = rd_texture;
	return true;
}

RID D3D11VulkanBridge::copy_and_import(ID3D11Texture2D *p_src, UINT p_src_subresource) {
	if (!p_src || !external_memory_win32_supported || !d3d11_context) {
		return RID();
	}
	D3D11_TEXTURE2D_DESC src_desc = {};
	p_src->GetDesc(&src_desc);

	if (!_ensure_pool(src_desc.Width, src_desc.Height)) {
		return RID();
	}

	PoolSlot &slot = pool[pool_next];
	pool_next = (pool_next + 1) % POOL_SIZE;

	// Single GPU-to-GPU copy. The dest texture is shareable with Vulkan; the
	// source is the MFT's private (non-shareable) decoder output. No CPU
	// staging, no PCIe traffic — same physical GPU memory throughout.
	// TODO: keyed-mutex sync; for now relies on natural frame-interval gap.
	d3d11_context->CopySubresourceRegion(
			slot.d3d11_tex.Get(), 0, 0, 0, 0,
			p_src, p_src_subresource, nullptr);
	d3d11_context->Flush();
	return slot.rd_texture;
}

void D3D11VulkanBridge::drop_pool() {
	RenderingDevice *rd = RenderingServer::get_singleton()
			? RenderingServer::get_singleton()->get_rendering_device()
			: nullptr;

	HMODULE vk_dll = GetModuleHandleA("vulkan-1.dll");
	PFN_vkGetDeviceProcAddr pfn_get_dev_proc = vk_dll
			? (PFN_vkGetDeviceProcAddr)GetProcAddress(vk_dll, "vkGetDeviceProcAddr")
			: nullptr;
	PFN_vkDestroyImage pfn_destroy_image = nullptr;
	PFN_vkFreeMemory pfn_free_memory = nullptr;
	if (pfn_get_dev_proc && vk_device) {
		pfn_destroy_image = (PFN_vkDestroyImage)pfn_get_dev_proc((VkDevice)vk_device, "vkDestroyImage");
		pfn_free_memory = (PFN_vkFreeMemory)pfn_get_dev_proc((VkDevice)vk_device, "vkFreeMemory");
	}

	for (uint32_t i = 0; i < POOL_SIZE; i++) {
		PoolSlot &slot = pool[i];
		if (rd && slot.rd_texture.is_valid()) {
			rd->free_rid(slot.rd_texture);
		}
		if (pfn_free_memory && slot.vk_memory) {
			pfn_free_memory((VkDevice)vk_device, (VkDeviceMemory)slot.vk_memory, nullptr);
		}
		if (pfn_destroy_image && slot.vk_image) {
			pfn_destroy_image((VkDevice)vk_device, (VkImage)slot.vk_image, nullptr);
		}
		if (slot.shared_handle) {
			CloseHandle(slot.shared_handle);
		}
		slot = PoolSlot();
	}
	pool_width = 0;
	pool_height = 0;
	pool_next = 0;
}

D3D11VulkanBridge::~D3D11VulkanBridge() {
	drop_pool();
}

#endif // WINDOWS_ENABLED
