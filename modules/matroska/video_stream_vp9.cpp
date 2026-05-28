/**************************************************************************/
/*  video_stream_vp9.cpp                                                  */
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

// VP9 uncompressed header parser
// Reference: VP9 Bitstream & Decoding Process Specification (Google) section 6.2
// https://storage.googleapis.com/downloads.webmproject.org/docs/vp9/vp9-bitstream-specification-v0.6-20160331-draft.pdf
//
// Bit-reading order verified against:
// - webrtc/modules/video_coding/utility/vp9_uncompressed_header_parser.cc
// - Khronos vk_video/vulkan_video_codec_vp9std.h

#include "video_stream_vp9.h"

#include "core/error/error_macros.h"

#define VP9_SYNC_CODE_0 0x49
#define VP9_SYNC_CODE_1 0x83
#define VP9_SYNC_CODE_2 0x42

// Big-endian bit reader: bits flow from MSB of byte[0] to LSB of byte[0],
// then MSB of byte[1], etc. `shift` tracks the bit position within the
// current byte (0 = MSB, 7 = LSB).
uint64_t VideoStreamVP9::read_bits(uint8_t p_bits) {
	uint64_t value = 0;
	for (uint8_t i = 0; i < p_bits; i++) {
		value <<= 1;
		value |= (src[0] >> (7 - shift)) & 1;
		shift++;
		if (shift == 8) {
			shift = 0;
			src++;
		}
	}
	return value;
}

uint64_t VideoStreamVP9::read_le(uint8_t p_bytes) {
	uint64_t value = 0;
	for (uint8_t i = 0; i < p_bytes; i++) {
		value |= static_cast<uint64_t>(read_bits(8)) << (i * 8);
	}
	return value;
}

int64_t VideoStreamVP9::read_su(uint8_t p_bits) {
	int64_t value = static_cast<int64_t>(read_bits(p_bits));
	bool sign = read_bits(1) != 0;
	return sign ? -value : value;
}

void VideoStreamVP9::parse_color_config(VideoCodingVP9Profile p_profile, VideoCodingVP9ColorConfig *r_color_config) {
	// Section 6.2.2: color_config()
	if (p_profile >= VIDEO_CODING_VP9_PROFILE_2) {
		uint8_t ten_or_twelve_bit = read_bits(1);
		r_color_config->bit_depth = ten_or_twelve_bit ? 12 : 10;
	} else {
		r_color_config->bit_depth = 8;
	}
	r_color_config->color_space = read_bits(3);
	if (r_color_config->color_space != 7 /* SRGB */) {
		r_color_config->color_range_full = read_bits(1) != 0;
		if (p_profile == VIDEO_CODING_VP9_PROFILE_1 || p_profile == VIDEO_CODING_VP9_PROFILE_3) {
			r_color_config->subsampling_x = read_bits(1);
			r_color_config->subsampling_y = read_bits(1);
			read_bits(1); // reserved_zero
		} else {
			r_color_config->subsampling_x = 1;
			r_color_config->subsampling_y = 1;
		}
	} else {
		r_color_config->color_range_full = true; // sRGB implies full range
		if (p_profile == VIDEO_CODING_VP9_PROFILE_1 || p_profile == VIDEO_CODING_VP9_PROFILE_3) {
			read_bits(1); // reserved_zero
		}
	}
}

void VideoStreamVP9::parse_frame_size(uint16_t *r_width, uint16_t *r_height) {
	// Section 6.2.3: frame_size()
	*r_width = static_cast<uint16_t>(read_bits(16) + 1);
	*r_height = static_cast<uint16_t>(read_bits(16) + 1);
}

void VideoStreamVP9::parse_render_size(uint16_t p_frame_width, uint16_t p_frame_height, uint16_t *r_render_width, uint16_t *r_render_height) {
	// Section 6.2.4: render_size()
	bool render_and_frame_size_different = read_bits(1) != 0;
	if (render_and_frame_size_different) {
		*r_render_width = static_cast<uint16_t>(read_bits(16) + 1);
		*r_render_height = static_cast<uint16_t>(read_bits(16) + 1);
	} else {
		*r_render_width = p_frame_width;
		*r_render_height = p_frame_height;
	}
}

void VideoStreamVP9::parse_loop_filter(VideoCodingVP9LoopFilter *r_loop_filter) {
	// Section 6.2.8: loop_filter_params()
	r_loop_filter->level = static_cast<uint8_t>(read_bits(6));
	r_loop_filter->sharpness = static_cast<uint8_t>(read_bits(3));
	r_loop_filter->mode_ref_delta_enabled = read_bits(1) != 0;
	if (r_loop_filter->mode_ref_delta_enabled) {
		r_loop_filter->mode_ref_delta_update = read_bits(1) != 0;
		if (r_loop_filter->mode_ref_delta_update) {
			for (int i = 0; i < 4; i++) {
				if (read_bits(1)) {
					r_loop_filter->ref_deltas[i] = static_cast<int8_t>(read_su(6));
				}
			}
			for (int i = 0; i < 2; i++) {
				if (read_bits(1)) {
					r_loop_filter->mode_deltas[i] = static_cast<int8_t>(read_su(6));
				}
			}
		}
	}
}

void VideoStreamVP9::parse_quantization(VideoCodingVP9Quantization *r_quantization) {
	// Section 6.2.9: quantization_params()
	r_quantization->base_q_idx = static_cast<uint8_t>(read_bits(8));
	// read_delta_q inline: 1 bit flag, then 4+1 bits signed if set
	auto read_delta_q = [&]() -> int8_t {
		if (read_bits(1)) {
			return static_cast<int8_t>(read_su(4));
		}
		return 0;
	};
	r_quantization->delta_q_y_dc = read_delta_q();
	r_quantization->delta_q_uv_dc = read_delta_q();
	r_quantization->delta_q_uv_ac = read_delta_q();
}

void VideoStreamVP9::parse_segmentation(VideoCodingVP9Segmentation *r_segmentation) {
	// Section 6.2.10: segmentation_params()
	r_segmentation->enabled = read_bits(1) != 0;
	if (r_segmentation->enabled) {
		r_segmentation->update_map = read_bits(1) != 0;
		if (r_segmentation->update_map) {
			for (int i = 0; i < 7; i++) {
				r_segmentation->tree_probs[i] = read_bits(1) ? static_cast<uint8_t>(read_bits(8)) : 255;
			}
			r_segmentation->temporal_update = read_bits(1) != 0;
			for (int i = 0; i < 3; i++) {
				r_segmentation->pred_probs[i] = r_segmentation->temporal_update
						? (read_bits(1) ? static_cast<uint8_t>(read_bits(8)) : 255)
						: 255;
			}
		}
		r_segmentation->update_data = read_bits(1) != 0;
		if (r_segmentation->update_data) {
			r_segmentation->abs_delta = read_bits(1) != 0;
			// Feature bit counts per VP9 spec (alt_q, alt_lf, ref_frame, skip).
			const uint8_t feature_bits[VIDEO_CODING_VP9_SEG_LVL_MAX] = { 8, 6, 2, 0 };
			const bool feature_signed[VIDEO_CODING_VP9_SEG_LVL_MAX] = { true, true, false, false };
			for (int i = 0; i < VIDEO_CODING_VP9_MAX_SEGMENTS; i++) {
				for (int j = 0; j < VIDEO_CODING_VP9_SEG_LVL_MAX; j++) {
					int16_t value = 0;
					uint8_t enabled = read_bits(1);
					r_segmentation->feature_enabled[i][j] = enabled;
					if (enabled) {
						if (feature_bits[j] > 0) {
							value = static_cast<int16_t>(read_bits(feature_bits[j]));
							if (feature_signed[j] && read_bits(1)) {
								value = -value;
							}
						}
					}
					r_segmentation->feature_data[i][j] = value;
				}
			}
		}
	}
}

// Helper to compute log2 of frame columns for tile parsing.
static uint8_t calc_min_log2_tile_cols(uint16_t p_mi_cols) {
	const uint32_t MAX_TILE_WIDTH_B64 = 64;
	uint32_t sb64_cols = (p_mi_cols + 7) >> 3;
	uint8_t min_log2 = 0;
	while ((MAX_TILE_WIDTH_B64 << min_log2) < sb64_cols) {
		min_log2++;
	}
	return min_log2;
}

static uint8_t calc_max_log2_tile_cols(uint16_t p_mi_cols) {
	const uint32_t MIN_TILE_WIDTH_B64 = 4;
	uint32_t sb64_cols = (p_mi_cols + 7) >> 3;
	uint8_t max_log2 = 1;
	while ((sb64_cols >> max_log2) >= MIN_TILE_WIDTH_B64) {
		max_log2++;
	}
	return max_log2 - 1;
}

void VideoStreamVP9::parse_tile_info(uint16_t p_frame_width, VideoCodingVP9TileInfo *r_tile_info) {
	// Section 6.2.14: tile_info()
	uint16_t mi_cols = (p_frame_width + 7) >> 3;
	uint8_t min_log2 = calc_min_log2_tile_cols(mi_cols);
	uint8_t max_log2 = calc_max_log2_tile_cols(mi_cols);
	r_tile_info->tile_cols_log2 = min_log2;
	while (r_tile_info->tile_cols_log2 < max_log2) {
		if (read_bits(1)) {
			r_tile_info->tile_cols_log2++;
		} else {
			break;
		}
	}
	r_tile_info->tile_rows_log2 = static_cast<uint8_t>(read_bits(1));
	if (r_tile_info->tile_rows_log2) {
		r_tile_info->tile_rows_log2 += static_cast<uint8_t>(read_bits(1));
	}
}

VideoDecodeVP9Frame VideoStreamVP9::parse_uncompressed_header(uint32_t p_size) {
	VideoDecodeVP9Frame frame;
	src_size = p_size;

	// frame_marker: 2 bits, must be 0b10
	uint8_t frame_marker = static_cast<uint8_t>(read_bits(2));
	ERR_FAIL_COND_V_MSG(frame_marker != 0b10, frame, "VP9: invalid frame_marker");

	// profile: low + high bit
	uint8_t profile_low = static_cast<uint8_t>(read_bits(1));
	uint8_t profile_high = static_cast<uint8_t>(read_bits(1));
	uint8_t profile = (profile_high << 1) | profile_low;
	if (profile == 3) {
		read_bits(1); // reserved_zero
	}
	frame.profile = static_cast<VideoCodingVP9Profile>(profile);

	// show_existing_frame
	if (read_bits(1)) {
		// frame_to_show_map_idx: 3 bits
		read_bits(3);
		return frame; // No further parsing for shown reference frame.
	}

	frame.frame_type = static_cast<VideoCodingVP9FrameType>(read_bits(1));
	frame.show_frame = read_bits(1) != 0;
	frame.error_resilient_mode = read_bits(1) != 0;

	if (frame.frame_type == VIDEO_CODING_VP9_KEY_FRAME) {
		// Sync code: 0x49 0x83 0x42 (24 bits)
		uint8_t sc0 = static_cast<uint8_t>(read_bits(8));
		uint8_t sc1 = static_cast<uint8_t>(read_bits(8));
		uint8_t sc2 = static_cast<uint8_t>(read_bits(8));
		ERR_FAIL_COND_V_MSG(sc0 != VP9_SYNC_CODE_0 || sc1 != VP9_SYNC_CODE_1 || sc2 != VP9_SYNC_CODE_2,
				frame, "VP9: invalid sync code");

		parse_color_config(frame.profile, &frame.color_config);
		parse_frame_size(&frame.frame_width, &frame.frame_height);
		parse_render_size(frame.frame_width, frame.frame_height, &frame.render_width, &frame.render_height);

		// All ref slots are refreshed on key frames.
		frame.refresh_frame_flags = 0xFF;
	} else {
		frame.intra_only = false;
		if (!frame.show_frame) {
			frame.intra_only = read_bits(1) != 0;
		}
		if (!frame.error_resilient_mode) {
			read_bits(2); // reset_frame_context
		}
		if (frame.intra_only) {
			uint8_t sc0 = static_cast<uint8_t>(read_bits(8));
			uint8_t sc1 = static_cast<uint8_t>(read_bits(8));
			uint8_t sc2 = static_cast<uint8_t>(read_bits(8));
			ERR_FAIL_COND_V_MSG(sc0 != VP9_SYNC_CODE_0 || sc1 != VP9_SYNC_CODE_1 || sc2 != VP9_SYNC_CODE_2,
					frame, "VP9: invalid sync code");
			if (frame.profile > VIDEO_CODING_VP9_PROFILE_0) {
				parse_color_config(frame.profile, &frame.color_config);
			} else {
				// Profile 0 intra-only inherits 8-bit 4:2:0.
				frame.color_config.bit_depth = 8;
				frame.color_config.subsampling_x = 1;
				frame.color_config.subsampling_y = 1;
			}
			frame.refresh_frame_flags = static_cast<uint8_t>(read_bits(8));
			parse_frame_size(&frame.frame_width, &frame.frame_height);
			parse_render_size(frame.frame_width, frame.frame_height, &frame.render_width, &frame.render_height);
		} else {
			frame.color_config = last_color_config;
			frame.refresh_frame_flags = static_cast<uint8_t>(read_bits(8));
			// ref_frame_idx (3) + ref_frame_sign_bias (1) per ref
			for (int i = 0; i < VIDEO_CODING_VP9_REFS_PER_FRAME; i++) {
				frame.ref_frame_idx[i] = static_cast<uint8_t>(read_bits(3));
				frame.ref_frame_sign_bias[VIDEO_CODING_VP9_LAST_FRAME + i] = static_cast<uint8_t>(read_bits(1));
			}
			// frame_size_with_refs: each ref bit (1) indicates "use this ref's size".
			bool found_ref = false;
			for (int i = 0; i < VIDEO_CODING_VP9_REFS_PER_FRAME; i++) {
				if (read_bits(1)) {
					uint8_t idx = frame.ref_frame_idx[i];
					frame.frame_width = ref_frame_width[idx];
					frame.frame_height = ref_frame_height[idx];
					found_ref = true;
					break;
				}
			}
			if (!found_ref) {
				parse_frame_size(&frame.frame_width, &frame.frame_height);
			}
			parse_render_size(frame.frame_width, frame.frame_height, &frame.render_width, &frame.render_height);
			frame.allow_high_precision_mv = read_bits(1) != 0;
			// read_interpolation_filter
			if (read_bits(1)) {
				frame.interpolation_filter = VIDEO_CODING_VP9_INTERP_SWITCHABLE;
			} else {
				uint8_t literal = static_cast<uint8_t>(read_bits(2));
				static const VideoCodingVP9InterpolationFilter literal_to_filter[4] = {
					VIDEO_CODING_VP9_INTERP_EIGHTTAP_SMOOTH,
					VIDEO_CODING_VP9_INTERP_EIGHTTAP,
					VIDEO_CODING_VP9_INTERP_EIGHTTAP_SHARP,
					VIDEO_CODING_VP9_INTERP_BILINEAR,
				};
				frame.interpolation_filter = literal_to_filter[literal];
			}
		}
	}

	if (!frame.error_resilient_mode) {
		frame.refresh_frame_context = read_bits(1) != 0;
		frame.frame_parallel_decoding_mode = read_bits(1) != 0;
	}
	frame.frame_context_idx = static_cast<uint8_t>(read_bits(2));

	parse_loop_filter(&frame.loop_filter);
	parse_quantization(&frame.quantization);
	parse_segmentation(&frame.segmentation);
	parse_tile_info(frame.frame_width, &frame.tile_info);

	frame.first_partition_size = static_cast<uint32_t>(read_bits(16));
	frame.uncompressed_header_size = static_cast<uint32_t>((src - src) /* placeholder */);

	// Cache state for next frame.
	last_frame_width = frame.frame_width;
	last_frame_height = frame.frame_height;
	last_color_config = frame.color_config;
	last_loop_filter = frame.loop_filter;
	last_segmentation = frame.segmentation;

	return frame;
}

bool VideoStreamVP9::parse_superframe_index(const uint8_t *p_buf, uint32_t p_size, Vector<uint32_t> *r_frame_sizes) {
	// Section B.1: superframe_index
	// Last byte: marker 110xxxyz where xxx = num_frames-1, yz = bytes_per_size - 1
	uint8_t marker = p_buf[p_size - 1];
	if ((marker & 0xE0) != 0xC0) {
		// Single frame, no superframe index.
		r_frame_sizes->clear();
		r_frame_sizes->push_back(p_size);
		return false;
	}
	uint8_t num_frames = (marker & 0x07) + 1;
	uint8_t bytes_per_size = ((marker >> 3) & 0x03) + 1;
	uint32_t index_size = 2 + num_frames * bytes_per_size;
	if (p_size < index_size) {
		r_frame_sizes->clear();
		r_frame_sizes->push_back(p_size);
		return false;
	}
	// Re-check the marker byte at the start of the index.
	uint8_t first_marker = p_buf[p_size - index_size];
	if (first_marker != marker) {
		r_frame_sizes->clear();
		r_frame_sizes->push_back(p_size);
		return false;
	}
	r_frame_sizes->clear();
	const uint8_t *index_ptr = p_buf + p_size - index_size + 1;
	for (uint8_t i = 0; i < num_frames; i++) {
		uint32_t frame_size = 0;
		for (uint8_t b = 0; b < bytes_per_size; b++) {
			frame_size |= static_cast<uint32_t>(*index_ptr++) << (b * 8);
		}
		r_frame_sizes->push_back(frame_size);
	}
	return true;
}

Error VideoStreamVP9::parse_container_metadata(const uint8_t *p_stream, uint64_t p_size) {
	// VP9 has no out-of-band metadata in the matroska CodecPrivate.
	// All decoder configuration is per-frame in the uncompressed header.
	return OK;
}

Error VideoStreamVP9::parse_container_block(const uint8_t *p_stream, size_t p_size, Vector<ParsedFrame> *r_frames) {
	Vector<uint32_t> frame_sizes;
	parse_superframe_index(p_stream, static_cast<uint32_t>(p_size), &frame_sizes);

	uint32_t offset = 0;
	for (int i = 0; i < frame_sizes.size(); i++) {
		uint32_t size = frame_sizes[i];
		if (offset + size > p_size) {
			break;
		}
		ParsedFrame pf;
		pf.header_offset = offset;
		// header_size is the uncompressed header byte count, which is only
		// known after parsing. Caller passes the same buffer to queue_decode
		// which re-parses it; tracking it here would require a pre-parse pass.
		// TODO: compute uncompressed_header_size in parse_uncompressed_header.
		pf.header_size = 0;
		pf.frame_size = size;
		r_frames->push_back(pf);
		offset += size;
	}
	return OK;
}

uint8_t *VideoStreamVP9::queue_decode(Span<uint8_t> p_frame_header, uint64_t p_frame_size) {
	src = p_frame_header.ptr();
	shift = 0;
	VideoDecodeVP9Frame frame = parse_uncompressed_header(static_cast<uint32_t>(p_frame_size));

	// TODO: submit decode to Vulkan via _create_video_session + command_video_session_decode_vp9
	// when VK_KHR_video_decode_vp9 wiring lands in RenderingDeviceDriverVulkan.
	(void)frame;
	return nullptr;
}

void VideoStreamVP9::submit_decode() {
	// TODO: flush pending decode commands.
}

Vector<uint8_t> VideoStreamVP9::present_frame() {
	// TODO: pop next presented frame from present_queue.
	return Vector<uint8_t>();
}

RID VideoStreamVP9::_create_video_session(RD::VideoSessionProfile p_session_template) {
	p_session_template.profile = video_profile;
	p_session_template.max_dpb_slots = VIDEO_CODING_VP9_NUM_REF_FRAMES + 1;
	p_session_template.max_active_references = VIDEO_CODING_VP9_REFS_PER_FRAME;

	RID rid = local_device->video_session_create(p_session_template);
	local_device->video_session_add_vp9_parameters(rid);
	return rid;
}

RID VideoStreamVP9::_create_texture_sampler(RD::SamplerState p_sampler_template) {
	return RID();
}

RID VideoStreamVP9::_create_texture(RD::TextureFormat p_texture_template, RD::TextureView p_view_template) {
	return RID();
}

VideoStreamVP9::VideoStreamVP9() {
	video_profile.operation = VIDEO_OPERATION_DECODE_VP9;
	video_profile.chroma_subsampling = VIDEO_CODING_CHROMA_SUBSAMPLING_420;
	video_profile.luma_bit_depth = 8;
	video_profile.chroma_bit_depth = 8;
}
