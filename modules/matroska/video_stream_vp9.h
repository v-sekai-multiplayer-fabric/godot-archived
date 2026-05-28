/**************************************************************************/
/*  video_stream_vp9.h                                                    */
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

#include "scene/resources/video_stream_encoding.h"
#include "servers/rendering/rendering_device.h"

class VideoStreamVP9 : public VideoStreamEncoding {
	GDCLASS(VideoStreamVP9, VideoStreamEncoding);

private:
	const uint8_t *src = nullptr;
	uint8_t shift = 0;
	uint32_t src_size = 0;

	// Reference frame state.
	RID reference_frames[VIDEO_CODING_VP9_NUM_REF_FRAMES];
	uint16_t ref_frame_width[VIDEO_CODING_VP9_NUM_REF_FRAMES] = {};
	uint16_t ref_frame_height[VIDEO_CODING_VP9_NUM_REF_FRAMES] = {};

	VideoProfile video_profile;
	Vector<RID> present_queue;

	// Last decoded frame state, used to fill in fields for non-key frames.
	uint16_t last_frame_width = 0;
	uint16_t last_frame_height = 0;
	VideoCodingVP9ColorConfig last_color_config;
	VideoCodingVP9LoopFilter last_loop_filter;
	VideoCodingVP9Segmentation last_segmentation;

	uint64_t read_bits(uint8_t p_bits);
	uint64_t read_le(uint8_t p_bytes);
	int64_t read_su(uint8_t p_bits);

	void parse_color_config(VideoCodingVP9Profile p_profile, VideoCodingVP9ColorConfig *r_color_config);
	void parse_frame_size(uint16_t *r_width, uint16_t *r_height);
	void parse_render_size(uint16_t p_frame_width, uint16_t p_frame_height, uint16_t *r_render_width, uint16_t *r_render_height);
	void parse_loop_filter(VideoCodingVP9LoopFilter *r_loop_filter);
	void parse_quantization(VideoCodingVP9Quantization *r_quantization);
	void parse_segmentation(VideoCodingVP9Segmentation *r_segmentation);
	void parse_tile_info(uint16_t p_frame_width, VideoCodingVP9TileInfo *r_tile_info);

	VideoDecodeVP9Frame parse_uncompressed_header(uint32_t p_size);

	// Superframe index parsing (last byte of frame).
	bool parse_superframe_index(const uint8_t *p_buf, uint32_t p_size, Vector<uint32_t> *r_frame_sizes);

protected:
	virtual RID _create_video_session(RD::VideoSessionProfile p_session_template) final override;
	virtual RID _create_texture_sampler(RD::SamplerState p_sampler_template) final override;
	virtual RID _create_texture(RD::TextureFormat p_texture_template, RD::TextureView p_view_template) final override;

public:
	virtual Error parse_container_metadata(const uint8_t *p_stream, uint64_t p_size) final override;
	virtual Error parse_container_block(const uint8_t *p_stream, size_t p_size, Vector<ParsedFrame> *r_frames) final override;

	virtual uint8_t *queue_decode(Span<uint8_t> p_frame_header, uint64_t p_frame_size) final override;
	virtual void submit_decode() final override;
	virtual Vector<uint8_t> present_frame() final override;

	VideoStreamVP9();
};
