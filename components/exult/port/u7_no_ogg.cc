// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// In the place of audio/OggAudioSample.cc: this port plays no Ogg Vorbis, so
// no data is ever an OggAudioSample. The music comes from the game's own
// MIDI files, the speech from its VOC files.

#include "OggAudioSample.h"

#include "databuf.h"

namespace Pentagram {
	OggAudioSample::OggAudioSample(std::unique_ptr<IDataSource> data) : AudioSample(nullptr, 0), oggdata(std::move(data)), locked(false) {}

	OggAudioSample::OggAudioSample(std::unique_ptr<uint8[]> data, uint32 size) : AudioSample(std::move(data), size), locked(false) {}

	void OggAudioSample::initDecompressor(void*) const {}

	uint32 OggAudioSample::decompressFrame(void*, void*) const {
		return 0;
	}

	void OggAudioSample::freeDecompressor(void*) const {}

	void OggAudioSample::rewind(void*) const {}

	bool OggAudioSample::isThis(IDataSource*) {
		return false;
	}
}    // namespace Pentagram
