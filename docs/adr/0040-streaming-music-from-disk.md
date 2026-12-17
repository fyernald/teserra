# ADR-0040: Streaming music from disk, on a thread of the audio engine

- **Status:** Proposed
- **Date:** 2026-12-17
- **Related:** #593 (audio: mixer, music and debug views), #311 (clip files), [ADR-0027 audio with miniaudio](0027-audio-miniaudio.md), [ADR-0035 pack files](0035-pack-files-and-mods.md), [audio](../architecture/audio.md#clips), [assets](../architecture/assets.md#import-settings)

## Context

[ADR-0027](0027-audio-miniaudio.md) made clips either decoded into memory or streamed, and streamed clips read from memory: "loaders receive bytes, not paths; streaming from disk waits for packed archives". A streamed Vorbis track therefore costs its whole file in memory, ~3 MB for three minutes, and a ten-minute WAV ambience costs all of its ~100 MB. #593 asks for music streamed from disk at a fixed small memory, and for a loop point, so a track's intro is heard once and the rest loops.

Since then the platform layer has `FileSystem::openRead()`, which returns a `FileReader` that reads a file in parts; pack files are read through it ([ADR-0035](0035-pack-files-and-mods.md)), so a reader can stand for a file in a pack, and packs are now mounted ([ADR-0035](0035-pack-files-and-mods.md), #585). What is missing is a way for a loader to get the file instead of its bytes, and a place where the reading happens.

What the solution must do:

- Hold a fixed amount of memory per playing voice, whatever the file's length.
- Never read the disk on miniaudio's audio thread: a slow disk must not stop the mix of every other sound.
- Keep the offline output exact and deterministic, so tests can check a streamed track sample by sample.
- Show when the disk falls behind, rather than hide it.
- Loop from a frame of the file, for decoded and streamed clips alike.

## Decision (proposed)

### Loaders that open their file

- `detail::AssetLoaderBase::readsWholeFile(settings)`, true by default, tells the registry whether to read a file before calling the loader. A loader that returns false gets no bytes and opens the file itself with **`AssetLoadContext::openRead()`**, which opens it through the mount table (`MountTable::openRead()`). The registry therefore reads an asset's sidecar before its file, not after it.
- `MountTable::openRead()` asks the mount's sources as `readFile()` does. A directory opens the file with `FileSystem::openRead()`. A pack opens its own reader of the pack file for a stored entry and reads the entry's range of it, so a streamed track costs no more memory in an exported game; a compressed entry is decompressed into memory when it is opened, so a streamed file should be stored as it is, which is how the pack tool stores a file whose sidecar says `"stream": true`.
- The audio loader returns false when the sidecar says `{"stream": true}`. Every other loader is unchanged.

### A clip streamed from disk

- **`AudioClip::streamFromFile(reader)`** keeps the open `FileReader` in a `StreamedFile` shared by the clip's copies and voices, with a mutex, because a reader reads one part at a time. Its header is read when it is made, so a bad file fails the load, not the first play.
- **Each voice** has its own decoder, which reads the file at its own position through a miniaudio virtual file system over the reader, and a single-producer, single-consumer **ring** of decoded `f32` frames. The voice's miniaudio data source reads only the ring.
- **`AudioEngineConfig::streamBufferMilliseconds`** (500 by default, 50 to 10000) sizes the ring: the longest the disk may stall without a gap, and each voice's memory (500 ms of 48 kHz stereo is 192 KB).

### Who reads the disk

- **A device engine** has one **streaming thread**, which tops up the ring of every voice streamed from disk four times per buffer length, and sleeps on a condition variable in between. The list of streams is guarded by a mutex that a voice's start and end take, so a stream never goes while it is read.
- **An offline engine** has no thread: `render()` tops the rings up between steps of a quarter of the buffer, on the thread that calls it, so a test's mix is the same every run.
- The audio thread never waits: when a ring is short, the voice plays silence for the missing frames, and **`streamUnderrunFrames()`** counts them for a debug view and tests. A read error ends the voice with one warning.

### Loop points

- **`AudioClip::withLoopStart(frame)`**, or `"loopStart"` in the sidecar (a frame of the file), makes a looping voice play the clip once and then loop from that frame to the end.
- Decoded and memory-streamed clips use miniaudio's loop point on their data source. A clip streamed from disk loops in its own decoder: it seeks back to the loop start when the file ends, so the ring holds the loop seamlessly, and its data source tells miniaudio that it manages its own loop.
- A loop start that is not before the end fails with `InvalidArgument`; a Vorbis file, whose length is unknown until it ends, loops from its start if the loop start turns out to be past its end.

### This replaces

The sentence of ADR-0027 "Streaming reads from memory … streaming from disk waits for packed archives". Streaming from memory stays (`AudioClip::stream(bytes)`) for a file a game already holds; the sidecar's `"stream"` now streams from disk.

## Alternatives considered

| Option | Why not (or why not now) |
|---|---|
| **miniaudio's resource manager** (`ma_resource_manager`, with its own job threads and async streams) | It does this job, but opens files by path through its own file system, so mounts and packs would need a second virtual file system, and it brings its own threads, caches and allocation into the engine for one feature. A ring and a decoder per voice are a few hundred lines that use the engine's file layer as it is. |
| **Read the disk on the audio thread** (a decoder over the file as the data source) | Simplest, but a seek or a slow read on a spinning disk or a network drive stalls every sound, and miniaudio's audio thread must not block. |
| **Read on the main thread in `update()`** | No new thread, but a long frame (a level load, a hitch) empties the rings, and the buffer would have to cover the longest frame of the game. |
| **Use the job system** | Jobs are for work inside a frame and finish before it ends; a stream is a long-running reader that wakes on its own schedule. |
| **A ring sized by the engine, not per voice** | Less memory with many voices, but voices of different files would compete for one buffer; music is one or two voices at a time. |
| **Hide underruns by repeating frames** | Sounds better for a moment, but hides a slow disk that a game should know about. |

## Consequences

**Positive**
- A ten-minute track takes the same memory as a ten-second one, and is read through the mount table like any asset.
- The audio thread never touches the disk, and offline mixes stay exact.
- Music can have an intro and a loop, from the sidecar, with no code.

**Negative / costs**
- **An architecture change:** the audio module now depends on the platform module (for `FileReader`), the asset registry gains a loader hook, and the audio engine owns a thread. The engine's other functions stay main-thread only.
- A clip streamed from disk keeps its file open while it, or a voice of it, lives.
- Each voice of a streamed clip decodes the file again; two voices of one track read it twice.
- A buffer shorter than a disk stall is a gap, counted but not prevented.

**Follow-up work**
- The music crossfade of the mixer and the demo (#593) use clips streamed from disk.
- The debug view of the audio engine can show `streamUnderrunFrames()`.

## Revisit if

- Games play many long streamed voices at once and the per-voice memory or decoding adds up (then a shared decode per clip).
- A platform without threads is supported (then the main thread or the job system fills the rings).
- Seeking within a streamed track becomes a feature (then seeks go through the streaming thread).
