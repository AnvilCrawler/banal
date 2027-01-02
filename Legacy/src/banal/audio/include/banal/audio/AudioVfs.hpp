#pragma once
// banal/audio/AudioVfs.hpp — the VFS hook (spec 08).
//
// The audio engine loads sound data through this interface instead of going
// straight to the filesystem, so the asset system can serve bytes from .pak
// files, memory or disk later without the engine knowing. miniaudio's
// ma_vfs_callbacks are adapted to this interface inside AudioEngine.cpp;
// nothing outside this module ever sees a miniaudio type.
//
// File handles are opaque u64 values owned by the implementation. Read past
// the end must report *pBytesRead = 0 (the adapter turns that into
// MA_AT_END, which the resource manager expects).
#include <banal/core/Base.hpp>

#include <cstddef>
#include <string>

namespace banal::audio {

enum class AudioVfsSeekOrigin { Start, Current, End };

class AudioVfs {
public:
    virtual ~AudioVfs() = default;

    // Opens `path` for reading. Returns false when the file does not exist.
    virtual bool Open(const std::string& path, u64* pOutFile) = 0;
    virtual void Close(u64 file) = 0;
    virtual bool Read(u64 file, void* pDst, size_t sizeInBytes, size_t* pBytesRead) = 0;
    virtual bool Seek(u64 file, i64 offset, AudioVfsSeekOrigin origin) = 0;
    virtual bool Tell(u64 file, i64* pCursor) = 0;
};

} // namespace banal::audio