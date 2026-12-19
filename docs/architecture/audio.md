# Audio

The audio module (`teserra_audio`, layer 3) plays sound: clips mixed into voices by miniaudio, into the sound device or offline ([ADR-0027](../adr/0027-audio-miniaudio.md)). It depends on core and assets; miniaudio is private to it.

Related: [assets](assets.md), [ADR-0020 handles](../adr/0020-generational-handles.md), [memory and performance](memory-and-performance.md).

## Scope

| v0.2 | Future |
|---|---|
| Clips made in code (`AudioClip::create`) | Effects (reverb, filters), recording |
| Voices with volume, pitch, pan, looping and positional 2D sound (#313) | Doppler, cones, occlusion |
| Device or offline output | Choosing a device, hot-plugging |
| WAV and OGG Vorbis files, decoded or streamed, from memory or from disk with a loop point (#311, #593) | FLAC and MP3; seeking in a streamed track |
| Volume buses: Master, Music, Effects; the App owns the engine and runs without a device (#312) | User-defined buses |
| `AudioSource` and `AudioListener` components, positional 2D sound (#313) | 3D listeners and cones |

## Clips

```cpp
std::vector<f32> beep(4800);
for (usize i = 0; i < beep.size(); ++i) beep[i] = 0.5F * std::sin(f32(i) * 0.06F);
audio::AudioClip clip = *audio::AudioClip::create(48000, 1, beep);
```

- An `AudioClip` holds interleaved `f32` samples, mono or stereo, at any sample rate from 8 kHz to 384 kHz; the mix resamples it. Bad formats and partial frames are `InvalidArgument`.
- Copies share the samples, and so do the voices that play the clip: a clip released while a voice plays it stays in memory until the voice ends. A clip is immutable.
- An empty clip (`AudioClip{}`) plays nothing.

## Clip files

```cpp
Asset<audio::AudioClip> coin = app.assets().load<audio::AudioClip>("assets://sounds/coin.wav");
Asset<audio::AudioClip> music = app.assets().load<audio::AudioClip>("assets://music/cave.ogg"); // streamed, below
```

- `audio::AudioClipLoader` loads `Asset<AudioClip>` from **`.wav`** (PCM 8, 16, 24 or 32-bit, or float) and **`.ogg`** (Vorbis, through stb_vorbis) files, mono or stereo, at the file's own rate. `audio::registerAssetLoaders(registry)` registers it, with an empty clip as the fallback: a missing sound logs one error and plays nothing. In code, `decodeAudio(bytes)` and `AudioClip::stream(bytes)` do the same from bytes.
- **Decoded** by default: the samples are decoded to `f32` when the clip loads. `AudioDecodeConfig::maxDecodedBytes` (default 256 MiB) refuses longer clips with `Unsupported`, before allocating when the file tells its length.
- **Streamed from disk** when the file's sidecar says `{"stream": true}` (`music/cave.ogg.tmeta`, [import settings](assets.md#import-settings), [ADR-0040](../adr/0040-streaming-music-from-disk.md)): the loader opens the file instead of reading it (`AssetLoadContext::openRead()`), and the clip keeps it open. Each voice has its own decoder, which reads the file a part at a time, and a ring of decoded samples `AudioEngineConfig::streamBufferMilliseconds` long (500 ms by default, 50 to 10000): a ten-minute track takes the same memory as a ten-second one, ~190 KB per voice at 48 kHz stereo. In code, `AudioClip::streamFromFile(reader)` does the same from a `platform::FileReader`.
- **Who reads the disk:** a device engine has one streaming thread, which tops the rings up four times per buffer length; the offline output reads them as `render()` mixes, between steps of a quarter of the buffer, so tests are exact. The audio thread never reads the disk: a voice whose ring runs short plays silence for the missing frames, which `AudioEngine::streamUnderrunFrames()` counts (0 on a healthy machine). A file that stops being readable ends its voice with one warning.
- **Streamed from memory:** `AudioClip::stream(bytes)` keeps an encoded file a game already holds, and each voice decodes it while it plays: a 3-minute Vorbis track takes ~3 MB instead of ~66 MB decoded.
- Starting a voice of a streamed clip creates its decoder (and the ring of one streamed from disk), which allocates; several voices of one streamed clip decode independently.
- **Loop points:** `"loopStart"` in the sidecar, or `AudioClip::withLoopStart(frame)` in code, makes a looping voice play the clip once and then loop from that frame to the end, so a track's intro is heard once. It works for decoded and streamed clips; a loop start that is not before the end is `InvalidArgument`, and a Vorbis file, whose length is unknown until it ends, loops from its start if the loop start turns out to be past its end.
- `isStreamed()` and `isStreamedFromFile()` tell the kinds apart. A streamed OGG Vorbis clip's `frameCount()` is 0: the length is unknown until it is decoded.
- **Errors** (logged once with the path by the registry): `InvalidData` for empty and malformed files, cut headers and other formats; `Unsupported` for more than two channels, sample rates outside 8 kHz to 384 kHz, and decoded clips over the limit. A WAV file cut inside its data plays the frames it has: miniaudio clamps the data chunk to the file, as WAV files from streaming tools often give wrong sizes.
- FLAC and MP3 are off ([ADR-0027](../adr/0027-audio-miniaudio.md)); each would be one define and a test.
- **Trust:** like images, sound files are trusted developer content; the decoders are not hardened against hostile files ([SECURITY.md](../../SECURITY.md)).

## Voices

```cpp
auto engine = audio::AudioEngine::create({});   // the default device
audio::VoiceHandle voice = engine->play(clip, {.volume = 0.5F, .pan = -0.3F, .loop = true});
engine->setPitch(voice, 1.5F);
engine->update();                               // once per frame: reclaims voices that ended
engine->stop(voice);
```

- `play(clip, PlayParams)` starts a voice and returns its `VoiceHandle`: `volume` (linear gain), `pitch` (speed and pitch together, greater than 0), `pan` (-1 left to 1 right, balance) and `loop`.
- A voice ends at the end of a clip it does not loop. `isPlaying()` is false from then on; `update()` reclaims the voice, which makes its handle stale. `stop()` ends a voice at once. Setters, `stop()` and `isPlaying()` ignore stale and null handles.
- `AudioEngineConfig::maxVoices` (default 32) voices play at once. When every voice is busy, a new one stops the least important, oldest voice and takes its place if its `priority` (default 128) is higher; otherwise `play()` returns a null handle and logs a warning once until a voice is free again.
- **Sounds that repeat** (#458): `maxInstances` caps the voices of one clip, `minInterval` spaces its starts, and `pitchVariation` and `volumeVariation` change each start by up to that share, from a sequence seeded by `AudioEngineConfig::seed`. `volume(voice)` and `pitch(voice)` read what a voice got.
- **Threading:** miniaudio mixes on its own audio thread, and a device engine reads clips streamed from disk on its own streaming thread. Every `AudioEngine` function is for the main thread.
- **Allocation:** starting a voice allocates a little (miniaudio's node for it, a decoder for a streamed clip, and the ring of one streamed from disk); a playing voice does not, streamed from disk or not, and neither do `update()` and the setters. miniaudio allocates through `operator new`.

## Buses

```cpp
engine->play(theme, {.loop = true, .bus = audio::Bus::Music});
engine->setBusVolume(audio::Bus::Music, 0.5F);   // the player's music slider
engine->setBusMuted(audio::Bus::Master, true);   // everything off
```

- A voice plays into a bus (`PlayParams::bus`, default `Effects`): `Music` and `Effects` feed `Master`, which applies to everything, including voices played on `Master` directly.
- `setBusVolume()` (linear, default 1) multiplies with the voices' own volumes and with Master's: a voice at 0.8 on Music at 0.5 with Master at 0.5 plays at 0.2. `setBusMuted()` silences a bus and keeps its volume; its voices go on playing silently.
- **Filters** (#773, part of #593). `setBusLowPass(bus, hz)` lets only the sound below a cutoff through (muffled, as under water or behind a wall) and `setBusHighPass(bus, hz)` only the sound above it (thin, as through a radio); 0 turns a filter off. They are miniaudio's 4th-order `ma_lpf_node` and `ma_hpf_node` between the bus's group and the output, made the first time a filter is asked for and connected only while it is on, so a bus without a filter costs nothing and sounds as before; the cutoff (kept from 20 Hz to 45 % of the sample rate) can change while the bus plays. `Music` and `Effects` have filters; Master has none (asserted), so a mix that is all muffled sets both. The engine does not smooth a cutoff, so it steps; the mixer sweeps it (see the mixer).
- **Echo** (part of #593). `setBusEcho(bus, delaySeconds, decay, wet)` makes the bus's sound come back after the delay, each repeat `decay` as loud as the one before (kept from 0 to 0.95, so it always dies away) and mixed at `wet` (0 to 1) over the dry sound, which is not changed. It is a node of the engine's own (`EchoNode`, a ring buffer in a miniaudio node: miniaudio's `ma_delay_node` scales the dry sound with the wet gain, so it cannot mix both), between the bus's group and the filters (echo first, then high-pass, then low-pass), made the first time it is asked for and connected only while it is on, so a bus without an echo costs nothing. The repeats go on after the voices that made them ended. The delay (1 ms to 2 s) is the size of the node's buffer, so changing it while the bus plays makes a new node and cuts the tail; `decay` and `wet` change in place. `Music` and `Effects` only, as the filters.
- **Compressor** (#833, part of #593). `setBusCompressor(bus, {.thresholdDb, .ratio, .attackSeconds, .releaseSeconds, .makeupDb})` turns the sound down when it is loud, so that an explosion does not drown a voice: the part of a frame's loudest channel that is over the threshold is cut by the ratio (4 : 1 lets 4 dB over through as 1 dB), the cut is smoothed in decibels with an attack to come in and a release to let go, and one gain applies to all channels so the picture does not shift. `makeupDb` is added afterwards. A ratio of 1 or less is off (`CompressorSettings{}`). It is a node of the engine's own (`CompressorNode`) first in the chain (compressor, echo, reverb, high-pass, low-pass), so the echo and the reverb repeat the compressed sound; it is made the first time it is asked for and connected only while it is on. It keeps running while it is quiet, so the reduction lets go. Values are kept in range (threshold -60 to 0 dB, ratio 1 to 20, attack 0 to 1 s, release 1 ms to 5 s, makeup -24 to 24 dB) and change while the bus plays. `Music` and `Effects` only. It has no look-ahead, so a very fast peak passes through for the length of the attack; a limiter is future work.
- **Reverb** (#831, part of #593). `setBusReverb(bus, roomSize, damping, wet)` gives the bus's sound the tail of a room: `roomSize` (0 to 1) is how long it lasts (the feedback of the comb filters, 0.7 to 0.98, so it always dies away), `damping` (0 to 1) how fast its high frequencies die, and `wet` (0 to 1) the share added to the dry sound, which is not changed; a `wet` of 0 is off. It is the Freeverb of Jezar (public domain) as a node of the engine's own (`ReverbNode`): for each channel eight comb filters in parallel and four all-pass filters in a row, with the delays of the later channels a little longer so that the channels differ, tuned for 44.1 kHz and scaled to the device's rate. It sits between the echo and the filters (echo, reverb, high-pass, low-pass), is made the first time it is asked for (about 110 KB for stereo at 48 kHz) and is connected only while it is on, so a bus without one costs nothing. The tail goes on after the voices that made it ended; the three values change while the bus plays. `Music` and `Effects` only. The mixer does not fade it yet.
- The buses are miniaudio sound groups (Master is the engine's own volume). User-defined buses are future work.

**A debug view** (#775, part of #593). `voices()` lists the voices that are playing, the oldest first, as `VoiceInfo` (handle, bus, volume, pitch, priority, loop, spatial, seconds played and the clip's length); it allocates, so it is for a window. The debug UI's **Audio** window (`debugui::AudioWindow`, [public-api.md](public-api.md)) shows the output, a table of the buses with a volume slider, a mute box and the voices on each (editing them changes the engine, to try a mix), a section of effects for Music and Effects (#837: the filters, the echo, the reverb and the compressor, each with its controls), and a table of the voices with a progress bar each.

## The mixer

`<teserra/audio/mixer.hpp>` (#706, part of #593). The engine's buses have a linear volume and a mute; an `AudioMixer` changes them smoothly, on top of the engine and without changing how it mixes. Call `update(engine, deltaSeconds)` once a frame: every fade moves by the frame and is written to the engine, along an S-shaped curve that starts and ends flat, so a level never steps (a step is a click).

- **Decibels.** `decibelsToGain()` and `gainToDecibels()`: 0 dB is 1, -6 dB about half, -80 dB or less is silence. `fadeBus(bus, gain, seconds)` and `fadeBusDecibels()` fade one bus from where it is.
- **Snapshots.** `defineSnapshot(name, {.gains = {master, music, effects}, .muted = {...}})` names a mix, such as a muffled underwater one, and `transitionTo(name, seconds)` blends every bus into it. A bus the snapshot unmutes is unmuted when the transition starts and one it mutes is muted when it ends, so the fade is heard either way. An undefined name returns false and changes nothing.
- **Voices.** `fadeVoice(engine, voice, volume, seconds, stopAtEnd)` fades one voice (a fade out stops it), and `crossfade(engine, outgoing, incoming, seconds)` fades one out and the other up from silence to the volume it has with equal-power curves, so two tracks keep about the same loudness and the rendered samples show no step. A stale or null handle is skipped, and a voice that ended while it faded leaves no fade behind. `crossfadeTo(engine, outgoing, clip, params, seconds)` starts the new track itself, at volume 0, and returns it: `crossfade()` silences a voice that is already playing, so one started just before can be heard for a moment at full volume, and `crossfadeTo()` cannot. A null `outgoing` fades the new track in alone; a clip the engine does not play returns a null handle and leaves the old track as it was. [`examples/mixer`](../../examples/mixer/main.cpp) switches between two tracks and into an underwater snapshot this way.
- **Not yet:** reverb, delay and a compressor on a bus. Filters and the debug view are below and above.

**Filters in the mixer** (#777, part of #593). `fadeBusLowPass(bus, hz, seconds)` sweeps a bus's cutoff from where it is to `hz` along the smooth curve, evenly in pitch (the logarithm of the cutoff moves, so half the time is half way between the two in octaves); 0 opens it to `AudioMixer::kOpenCutoffHz` (20 kHz) and then turns the filter off, and opening a bus that has no filter does nothing. `MixSnapshot::lowPass` has a cutoff per bus (0 for none), and `transitionTo()` sweeps it together with the volumes, so an "underwater" snapshot that sets Music and Effects to 400 Hz muffles the mix as it fades in and a snapshot without one opens it again. Master has no filter, so its entry is not used.

**Reverb in the mixer** (#835, part of #593). `fadeBusReverb(bus, wet, seconds)` fades a bus's reverb share from where the mixer last set it (0 before the first fade) to `wet` along the smooth curve, and a fade to 0 turns the reverb off at the end; `reverb(bus)` is the share. The room size and the damping stay the engine's own: set them first with `engine.setBusReverb(bus, room, damping, 0)`, which keeps them while the reverb is off. `MixSnapshot::reverb` has a share per bus (0 for none), swept by `transitionTo()` with the volumes and the filters, so a "cave" snapshot brings the reverb in as the mix fades and one without it takes it out; a transition between snapshots with no reverb never makes the node. Master has no reverb, so its entry is not used.

## Containers and playlists

`<teserra/audio/sound_container.hpp>` (part of #593). Both pick from their clips with their own `Random`, so the same seed picks the same clips in the same order, and neither changes how the engine mixes.

- **SoundContainer.** A few takes of one sound, such as footsteps: `play(engine, params)` picks a clip and plays it with the params, which can still vary the pitch and volume of each start. `PickOrder::Random` picks any clip but the last one played, `Shuffle` plays every clip once per round in a random order and never starts a round with the clip that ended the one before, and `Sequence` plays them in order. With one clip it always plays that one; empty, it plays nothing. `next()` picks without playing, `startRound()` starts a new round and `reset()` starts the picks over.
- **Playlist.** Tracks that play one after another, on the Music bus by default: `start(engine)` plays the first track of a round and `update(engine)`, once a frame after the engine's, starts the next when the one playing ended, so up to a frame separates two tracks. It plays in order or shuffled, and repeats or stops after one round. A track the engine does not play (every voice busy, an empty clip) counts as ended. `skip(engine)` moves on at once; `skip(engine, false)` leaves the old track playing, so an `AudioMixer` can crossfade the two. A track never loops, as it would never end.
- **Not yet:** a container or playlist as a scene component or a clip file, weights per clip, and a gapless or timed crossfade between tracks.

## Positional sound

```cpp
engine->play(buzz, {.loop = true, .spatial = true, .position = {12.0F, 3.0F, 0.0F}, .maxDistance = 15.0F});
engine->setListenerPosition({10.0F, 2.0F, 0.0F});   // the camera
```

- A voice with `PlayParams::spatial` is panned and attenuated by its `position` relative to the listener, through miniaudio's spatializer. The listener faces -Z with +Y up, so in 2D (z = 0) a voice at a greater x is on the right ([ADR-0024](../adr/0024-coordinate-conventions.md)).
- Attenuation is linear: full volume up to `minDistance` (default 1 world unit), silent from `maxDistance` (default 20). There is no Doppler: a fast 2D source would change pitch.
- `setPosition()`, `setSpatial()`, `setDistances()` and `setListenerPosition()` change them while voices play. Positions are 3D already, so a 3D game sets z and the spatializer works unchanged.

## Scene components

```cpp
level.add<scene::AudioSource>(waterfall, {.clip = app.assets().load<audio::AudioClip>("assets://water.ogg"),
                                          .loop = true, .spatial = true, .maxDistance = 12.0F});
level.add<scene::AudioListener>(camera);
```

- `scene::AudioSource` (`<teserra/scene/audio_components.hpp>`, with the audio module) plays its `clip` while the entity has it and `playing` is true, on its `bus`, at its `volume` and `pitch`, `loop`ing or not. It holds the clip's `Asset`, so the clip stays loaded while the entity has it ([#264](https://github.com/fyernald/teserra/issues/264) finding 1). A clip made in code goes through `assets.load<audio::AudioClip>(path, create)`.
- `scene::AudioListener`, a tag, marks the entity the player hears from, usually the camera; the first one found is used. Without one, the listener stays where it last was (the origin at first).
- The audio system (`scene.audio`, PostUpdate, after the transforms) starts a source's voice, applies `volume`, `pitch` and the distances each frame, and moves spatial voices to their entity's world position. It stops a voice when the component or the entity goes away or `playing` turns false. A voice that ended (a clip it does not loop) stays ended until `playing` turns false and true again.
- A scene stops its sources' voices when it exits (a scene switch) or resets; sources still playing start over when it runs again.
- The system uses the `audio::Audio` resource the App inserts; a scene the App has not run plays nothing. The voices of a scene's sources are its `scene::AudioSourceVoices` resource.
- One-shot sounds (a coin, a hit) are `play()` calls in systems; components are for sounds with a lifetime.

## In the App

- The App owns an `AudioEngine` (`app.audio()`), configured by `AppConfig::audio` (`AudioSettings`: `enabled`, `sampleRate`, `channels`, `maxVoices`), and calls its `update()` after each frame. It registers `AudioClipLoader` with its asset registry, so `app.assets().load<audio::AudioClip>(path)` works in every game.
- It opens the default sound device. **Without one** (CI machines, a computer without a sound card, a failed open), it logs one warning, "No sound: ...", and uses the offline output, so the game runs the same, silently. Initialization fails only for invalid settings. `AppConfig::audio.enabled = false`, or `--no-audio` on the command line, uses the offline output without a warning.
- Every scene's world has the engine as the `audio::Audio` resource (`{AudioEngine* engine}`), so systems play sounds: `ctx.resource<audio::Audio>().engine->play(coin)`, with `writesResource<audio::Audio>()`.
- The debug UI's Stats window shows the voices in use and whether a sound device is open.
- miniaudio's own errors go to the log as warnings: a machine without a sound device logs several while miniaudio tries its backends, and the failures that matter come back as results the engine reports.

## Outputs

| Output | Use |
|---|---|
| `Output::Device` | The system's default sound device (WASAPI on Windows; PulseAudio, PipeWire or ALSA on Linux, opened at run time). `create()` fails with `DeviceFailure` without one. The mix is converted to the device's format if it differs. |
| `Output::Offline` | No device. `render(frames)` mixes the next frames on demand, interleaved. Tests check exact samples this way; the App uses it on a machine without sound and with `--no-audio`, and reads each frame's worth of samples (at most 0.25 s) and drops them, so voices end and free up on time as on a device (#403). |

The mix format is `AudioEngineConfig::sampleRate` (default 48 kHz) and `channels` (1 or 2, default 2). A mono clip plays on both channels.

## Examples

- `examples/demo_game` synthesizes its sounds in code (`sound.cpp`): effects played from its systems, and a tune that loops as an `AudioSource` on the Music bus in the menu and the level. M mutes the music.
- `examples/sound` uses files: `blip.wav` decoded, `tune.ogg` streamed by its sidecar, and a spatial voice that circles the listener. Its files come from `tools/scripts/make_audio_fixtures.py`.

## Testing

- Offline-output tests play clips of constant values, which every resampler keeps, and check the mixed samples: volumes, panning, looping, ends, stopping, pitch, resampling and released clips (`engine/audio/tests/`).
- Container tests check the picks of each order on indices (no repeat in Random, whole rounds in Shuffle, the same picks for the same seed), and a playlist of clips of different constant values moves from track to track on the offline output.
- Decoding tests write WAV files in code (`engine/audio/tests/wav.hpp`) and decode them to exact samples; `tone.ogg`, an original tone written by `tools/scripts/make_audio_fixtures.py`, decodes close to its sine, and streamed clips mix the same samples as decoded ones.
- Disk-streaming tests read a ten-minute WAV through a reader that counts its reads: the offline mix plays its exact samples with no allocation and no underrun while reading the file once, a part at a time; loop points are checked for decoded, memory-streamed and disk-streamed clips, and a file that stops being readable ends its voice.
- A device test opens the default device and skips when there is none (CI machines). Example smoke runs pass `--no-audio`, so a test run plays no sound.
- The leak check keeps miniaudio's names (`ma_*`, `MA_*`) and `<miniaudio.h>` inside `engine/audio/src/`.
