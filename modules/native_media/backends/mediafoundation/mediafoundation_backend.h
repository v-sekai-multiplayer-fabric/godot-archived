/**************************************************************************/
/*  mediafoundation_backend.h                                             */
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

#include "modules/native_media/native_media_backend.h"

// Windows Media Foundation backend.
//
// AUDIO TODO: port the COM-based IMFSampleGrabberSinkCallback decode pipeline
// from the vsk-wmf-audio-4.5 branch (d359cc0533, Mark Kuo) —
// audio_sample_grabber + IMFSourceReader topology. Keep the resample_audio /
// convert_to_float helpers. Co-Author when porting: Mark Kuo
// <starryalley@gmail.com>.
//
// VIDEO TODO: port from godotengine PR 108976, but FIX the perf bug.
// PR 108976 builds a topology with a VideoProcessor MFT to convert ARGB32 ->
// RGBA8 on CPU per-pixel — that's the "massive bug where video playback is
// very slow." Don't repeat it:
//   - Configure the WMF source reader to deliver NV12 (MFVideoFormat_NV12)
//     directly. Skip the color-converting MFT entirely.
//   - Upload Y + CbCr planes to a 2-plane texture and run
//     servers/rendering/video/ycbcr_sampler.glsl on the GPU to produce RGBA.
//     This is the same compute path the Vulkan video decoder already uses, so
//     the present surface stays uniform across fast-path and fallback.
//   - Keep PR 108976's 24-frame ring + event-driven (MF_EVENT_FLAG_NO_WAIT)
//     polling — that part was fine. The slowness was the per-pixel loop.
class MediaFoundationBackend : public NativeMediaBackend {
public:
	virtual Error open(const Vector<uint8_t> &p_data, ContainerFormat p_hint) override;
	virtual AudioInfo get_audio_info() const override;
	virtual VideoInfo get_video_info() const override;
	virtual int decode_audio(AudioFrame *p_buffer, int p_frames) override;
	virtual Error decode_video_frame(Vector<uint8_t> *r_buffer, double *r_pts_seconds) override;
	virtual Error seek(double p_time_seconds) override;
	virtual void reset() override;
	virtual String get_backend_name() const override { return "MediaFoundation"; }
};
