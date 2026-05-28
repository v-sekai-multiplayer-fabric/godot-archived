/**************************************************************************/
/*  avfoundation_backend.h                                                */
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

// macOS / iOS / visionOS backend using AVFoundation + AudioToolbox.
//
// TODO: AVAssetReader on an AVAsset constructed from an in-memory data
// reference (write to NSTemporaryDirectory if AVAsset can't take raw bytes).
// AVAssetReaderTrackOutput configured with kCMSampleBufferAttachmentKey for
// linear-PCM Float32 audio + kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
// (NV12) video. Implementation goes in .mm (Objective-C++).
class AVFoundationBackend : public NativeMediaBackend {
public:
	AVFoundationBackend();
	~AVFoundationBackend();

	virtual Error open(const Vector<uint8_t> &p_data, ContainerFormat p_hint) override;
	virtual AudioInfo get_audio_info() const override;
	virtual VideoInfo get_video_info() const override;
	virtual int decode_audio(AudioFrame *p_buffer, int p_frames) override;
	virtual bool is_audio_eof() const override { return true; }
	virtual Error decode_video_frame(Vector<uint8_t> *r_buffer, double *r_pts_seconds) override;
	virtual Error seek(double p_time_seconds) override;
	virtual void reset() override;
	virtual String get_backend_name() const override { return "AVFoundation"; }

private:
	void *opaque = nullptr; // Objective-C state (AVAssetReader+) lives in .mm.
};
