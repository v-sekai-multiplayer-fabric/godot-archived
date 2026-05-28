/**************************************************************************/
/*  mediafoundation_backend.cpp                                           */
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

#include "mediafoundation_backend.h"

Error MediaFoundationBackend::open(const Vector<uint8_t> &p_data, ContainerFormat p_hint) {
	return ERR_UNAVAILABLE;
}

NativeMediaBackend::AudioInfo MediaFoundationBackend::get_audio_info() const {
	return AudioInfo();
}

NativeMediaBackend::VideoInfo MediaFoundationBackend::get_video_info() const {
	return VideoInfo();
}

int MediaFoundationBackend::decode_audio(AudioFrame *p_buffer, int p_frames) {
	return 0;
}

Error MediaFoundationBackend::decode_video_frame(Vector<uint8_t> *r_buffer, double *r_pts_seconds) {
	return ERR_UNAVAILABLE;
}

Error MediaFoundationBackend::seek(double p_time_seconds) {
	return ERR_UNAVAILABLE;
}

void MediaFoundationBackend::reset() {}
