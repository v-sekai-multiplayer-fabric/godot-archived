/**************************************************************************/
/*  video_coding_vp9_decode.h                                             */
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

#include "video_coding_vp9.h"

struct VideoDecodeVP9Frame {
	VideoCodingVP9Profile profile = VIDEO_CODING_VP9_PROFILE_0;
	VideoCodingVP9FrameType frame_type = VIDEO_CODING_VP9_KEY_FRAME;

	bool show_frame = true;
	bool error_resilient_mode = false;
	bool intra_only = false;

	uint16_t frame_width = 0;
	uint16_t frame_height = 0;
	uint16_t render_width = 0;
	uint16_t render_height = 0;

	VideoCodingVP9ColorConfig color_config;

	uint8_t refresh_frame_flags = 0;
	uint8_t ref_frame_idx[VIDEO_CODING_VP9_REFS_PER_FRAME] = {};
	uint8_t ref_frame_sign_bias[4] = {};

	bool allow_high_precision_mv = false;
	VideoCodingVP9InterpolationFilter interpolation_filter = VIDEO_CODING_VP9_INTERP_EIGHTTAP;

	bool refresh_frame_context = false;
	bool frame_parallel_decoding_mode = false;
	uint8_t frame_context_idx = 0;

	VideoCodingVP9LoopFilter loop_filter;
	VideoCodingVP9Quantization quantization;
	VideoCodingVP9Segmentation segmentation;
	VideoCodingVP9TileInfo tile_info;

	uint32_t first_partition_size = 0;
	uint32_t uncompressed_header_size = 0;
};
