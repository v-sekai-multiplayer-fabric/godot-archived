/**************************************************************************/
/*  video_coding_vp9.h                                                    */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/

#pragma once

#include <cstdint>

// VP9 spec constants (from vk_video/vulkan_video_codec_vp9std.h)
#define VIDEO_CODING_VP9_NUM_REF_FRAMES 8
#define VIDEO_CODING_VP9_REFS_PER_FRAME 3
#define VIDEO_CODING_VP9_MAX_SEGMENTS 8
#define VIDEO_CODING_VP9_SEG_LVL_MAX 4

enum VideoCodingVP9Profile : uint8_t {
	VIDEO_CODING_VP9_PROFILE_0 = 0, // 8-bit 4:2:0
	VIDEO_CODING_VP9_PROFILE_1 = 1, // 8-bit 4:2:2 or 4:4:4
	VIDEO_CODING_VP9_PROFILE_2 = 2, // 10/12-bit 4:2:0
	VIDEO_CODING_VP9_PROFILE_3 = 3, // 10/12-bit 4:2:2 or 4:4:4
};

enum VideoCodingVP9FrameType : uint8_t {
	VIDEO_CODING_VP9_KEY_FRAME = 0,
	VIDEO_CODING_VP9_NON_KEY_FRAME = 1,
};

enum VideoCodingVP9RefFrame : uint8_t {
	VIDEO_CODING_VP9_INTRA_FRAME = 0,
	VIDEO_CODING_VP9_LAST_FRAME = 1,
	VIDEO_CODING_VP9_GOLDEN_FRAME = 2,
	VIDEO_CODING_VP9_ALTREF_FRAME = 3,
};

enum VideoCodingVP9InterpolationFilter : uint8_t {
	VIDEO_CODING_VP9_INTERP_EIGHTTAP = 0,
	VIDEO_CODING_VP9_INTERP_EIGHTTAP_SMOOTH = 1,
	VIDEO_CODING_VP9_INTERP_EIGHTTAP_SHARP = 2,
	VIDEO_CODING_VP9_INTERP_BILINEAR = 3,
	VIDEO_CODING_VP9_INTERP_SWITCHABLE = 4,
};

struct VideoCodingVP9ColorConfig {
	uint8_t bit_depth = 8;
	uint8_t color_space = 0; // BT_601 default
	bool color_range_full = false;
	uint8_t subsampling_x = 1; // 4:2:0
	uint8_t subsampling_y = 1;
};

struct VideoCodingVP9LoopFilter {
	uint8_t level = 0;
	uint8_t sharpness = 0;
	bool mode_ref_delta_enabled = false;
	bool mode_ref_delta_update = false;
	int8_t ref_deltas[4] = { 0, 0, 0, 0 };
	int8_t mode_deltas[2] = { 0, 0 };
};

struct VideoCodingVP9Quantization {
	uint8_t base_q_idx = 0;
	int8_t delta_q_y_dc = 0;
	int8_t delta_q_uv_dc = 0;
	int8_t delta_q_uv_ac = 0;
};

struct VideoCodingVP9Segmentation {
	bool enabled = false;
	bool update_map = false;
	bool temporal_update = false;
	bool update_data = false;
	bool abs_delta = false;
	uint8_t tree_probs[7] = {};
	uint8_t pred_probs[3] = {};
	int16_t feature_data[VIDEO_CODING_VP9_MAX_SEGMENTS][VIDEO_CODING_VP9_SEG_LVL_MAX] = {};
	uint8_t feature_enabled[VIDEO_CODING_VP9_MAX_SEGMENTS][VIDEO_CODING_VP9_SEG_LVL_MAX] = {};
};

struct VideoCodingVP9TileInfo {
	uint8_t tile_cols_log2 = 0;
	uint8_t tile_rows_log2 = 0;
};
