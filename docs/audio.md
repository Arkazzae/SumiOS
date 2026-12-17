# Audio

`components/audio` holds an MP3 decoder for the Music app, written from ISO/IEC 11172-3 and 13818-3. `components/player` holds what plays a stream or a file after the app is closed, see [Player](#player).

## What it decodes

- Layer III of MPEG-1 (32, 44.1 and 48 kHz), MPEG-2 (16, 22.05 and 24 kHz) and MPEG-2.5 (8, 11.025 and 12 kHz).
- Every bit rate, VBR, mono, stereo, middle/side and intensity stereo, long, short and mixed blocks, the bit reservoir. A CRC is skipped, not checked. Free format is refused.
- An ID3v2 tag is skipped, and so is junk before and between frames. A header is trusted only when the next one agrees. A broken frame gives silence for its length.
- The Xing or Info frame and the LAME tag give the length, the encoder delay and padding, and the seek table. Samples come out without the gaps the encoder added.

## Use

```c
static mp3_t m; /* 15.2 KB: keep it off the stack. */
int16_t pcm[2 * MP3_MAX_SAMPLES]; size_t used;
mp3_init(&m);
for (;;) {
    int n = mp3_decode(&m, buf + at, have - at, at_end, pcm, &used);
    if (!n && !used && at_end)
        break;
    /* When used is 0, move the rest to the front and read at least MP3_MIN_INPUT bytes. */
    at += used; /* n samples per channel, m.channels of them, interleaved, at m.rate. */
}
```

`mp3_seek` takes a sample and returns the byte of the file to read from next. It is exact at a constant bit rate, and within a frame with the seek table of a VBR file.

## Memory

The state is 15 584 bytes in `mp3_t`: the synthesis buffer takes 5 KB, the spectrum and the overlap 4.5 KB each, the reservoir and the main data of one granule 1 KB. The constant tables are 7.9 KB: Huffman trees 4.3 KB, the synthesis window 1 KB, the powers 1 KB. The stack is 900 bytes at the deepest, by the S3 compiler's own count.

## Arithmetic

All integer: the spectrum is Q25 and the filter bank Q23, with 32 x 32 multiplies that keep the high half, one S3 instruction. The S3 compiler makes the window loop 17 instructions per pair of taps in integer and 16 in float, so float gains nothing there. Integer gives the same output on every compiler, so the tests store checksums, and the vector unit that may later run the window and the DCT only multiplies integers. Cuts at the inputs of the IMDCT and the DCT keep values in range, far above what a real file reaches.

## Tables

The codes, the band widths and the synthesis window are the values printed in the standards. Every code, width and window value was compared with [minimp3](https://github.com/lieff/minimp3), which is in the public domain. Everything else comes from formulas, and the tests compute it again.

## Accuracy

Against mpg123 in floating point, on the 16-bit output, without dither, in units of the last bit. The standard asks for an rms below 0.289 and a largest error below 2.

| File | Kind | rms | Largest |
|---|---|---|---|
| cbr128 | 44.1 kHz, 128 kbit/s | 0.279 | 0.87 |
| vbr48 | 48 kHz, VBR | 0.271 | 0.96 |
| mono32crc | 32 kHz, mono, CRC | 0.279 | 0.72 |
| s320 | 44.1 kHz, 320 kbit/s, left/right | 0.272 | 1.15 |
| short96 | 32 kHz, short blocks | 0.279 | 0.78 |
| lsf22, lsf16, lsf24vbr | MPEG-2 | 0.279 to 0.280 | 0.86 |
| m25_11, m25_8 | MPEG-2.5 | 0.282 to 0.284 | 0.64 |

Rounding to 16 bits alone gives 0.27 to 0.28, and the decoder adds about 0.04 to it. It is never more than one step off the rounded reference. Across 67 encodings of tones, sweeps, noise and clipping at every rate, the largest error stays below 1.23 and the decoder adds 0.017 to 0.062. The rms passes the limit on 28 of them. The other 39 are above it by at most 0.037: on 18 of those, rounding alone is already above, up to 0.322 for a tone at 8 kHz.

LAME never writes intensity stereo or mixed blocks. They are checked on frames built by hand, against a decoder written in Python from the standard: rms 0.27 to 0.29. For MPEG-1, mpg123 agrees with it. For intensity stereo in MPEG-2 and 2.5, mpg123 and ffmpeg disagree with it and with each other, so that part follows a reading of the standard that no other decoder confirms.

## Speed

On the computer it was written on, a 320 kbit/s stereo file of loud noise decodes 700 times faster than it plays, 32 ns per pair of samples. On the S3 it is only counted so far, from the compiler's code: about 540 instructions per pair at 320 kbit/s, 620 000 per frame. The window takes 175, the DCT 133, the IMDCT 108 and Huffman decoding about 100, a rough guess. That is already the whole budget of 544 cycles before any wait for memory, so the target needs the vector unit for the window and the DCT.

Still to measure on the device: cycles per frame of the hardest files against the budget of 544 per pair, with flash wait states and the cache. Whether the tables are faster in internal RAM. Stack and the time of a seek, through the real playback task and card reads.

## Player

Apps hand a list of stations or files to `os_play` in [`play.h`](../sdk/include/sumios/play.h), and the system plays it until somebody stops it, also after the app is closed. The parts that need no device live in `components/player` and are tested on a computer. The parts on the device are in `components/system`: [`sound.c`](../components/system/src/sound.c) and [`play.c`](../components/system/src/play.c). Home reads and controls the list through [`system/play.h`](../components/system/include/system/play.h), whoever's list it is.

**Two tasks on core 0.** The sound task is the only one that touches the sound chip. It plays the tones of `os_tone` over the music: it reads the ring, decodes, changes the rate, mixes and feeds the chip, all in mono from the decoder on. It switches the chip on when there is something to hear and off after a second of nothing. The stream task exists only while there is a list. It owns the state machine, the file or the connection, the server's answer and the song names, writes the ring, and holds Wi-Fi while a stream is open. Requests from apps and from home reach it through a queue. The sound task runs above the stream task, both above the radio task and below the drivers of Wi-Fi and the network.

**Handing over.** Before each new source the stream task stops writing and counts the source on, and the sound task empties the ring and starts the decoder again. A seek opens the file at its start, the sound task decodes the first frame for the rate and the seek table, and says which byte to read on from. A file has ended when the ring has played out, not when the last byte was read. The sound task never waits for the stream task.

**Never stuck.** Names are looked up through lwIP's callback, sockets do not block, and every wait is a select or a queue of at most 30 ms. One step of a TLS handshake can compute for longer, so pausing, stopping and stepping silence the music from the caller's own task at once, and the facts follow when the stream task is next awake.

**Streams.** `http://` goes over a plain socket and is the usual case. `https://` goes through ESP-TLS with the certificate bundle, only when `radio_room` says there is room, and never moves to `http://`, not by a redirect and not by a list. Addresses from apps, lists and redirects of strangers are checked by [`url.h`](../components/player/include/player/url.h): nothing that could end a header line or hide another host. A redirect to a path stays on the same server. The request asks for song names and sends no name of the device. A body ends with its last chunk or its Content-Length, so a server that keeps the connection open is not waited for. A stream that starts with a file, such as a greeting, plays on past the end that the file's Info frame names. Eight seconds without a byte while there is room is a lost connection. Nothing is logged: not a station, an address or a song.

**Files** are read with the card and the FAT of the apps, behind one lock, as a file of the player's own. It keeps the card mounted when the app that started the song closes, and another app can use the card meanwhile. A card that goes fails the file like the app's, and the list moves on or gives up. A file that is not MP3 is skipped like one that is not there, also though it filled the buffer first. Only a file that played to its end counts as played: the list gives up when all its files failed in a row, and a broken last file ends it like a good one.

**Pictures** are constants in an app's package. `os_play` keeps them where they lie in the view of the `apps` partition, which stays mapped, so they stay readable after the app closes and another one takes the window. A picture anywhere else is dropped. When the pages of that package are erased, the list stops first.

**Nothing plays by itself**, not after a restart and not when an app opens.

**Memory.** A list takes one block of 62,376 bytes when `os_play` starts it, and 7 KB for the stack of its task. Both come back when it stops. A second list reuses the block. Without the memory `os_play` returns false and what plays goes on.

| In the block | Bytes |
|---|---|
| Ring | 32,768 |
| Decoder state | 15,584 |
| Decoded frame and decoder input | 6,656 |
| Copied list | 4,744 |
| Server's answer, song names, address | 2,600 |

The sound task has 5.2 KB of static memory, 4 KB of it its stack, 0.9 KB more than the tone task had. A stream over TLS takes about 40 KB more while it is open, and the radio asks for 48 KB before it starts one. From the 340 KB free with the launcher on screen, Wi-Fi takes 28 KB and a list 70 KB, so about 240 KB stay free for an app while a stream plays over http and about 195 KB over https. An app's block is at most 128 KB. These are sums, not yet measured together.

**Flash.** While a page is erased everything in flash stands still, 17 to 24 ms for 4 KB and 43 to 48 ms for 64 KB of empty pages. The queue in front of the chip holds ten buffers of 5.8 ms, 58 ms in 5 KB from the first sound on, and a block is due when one has played, so 52 ms must outlast the stall and the decoding of a frame. With five buffers, 29 ms, a setting written every 100 ms made 216 blocks late in 90 s; with ten, none. The interrupt that hands played buffers back runs from internal RAM (`CONFIG_I2S_ISR_IRAM_SAFE`, 260 bytes): from flash it would hand back only the last buffer after a stall, and the others would play again what they held. A write keeps flash still for at most 1 KB, about 2.4 ms. So settings and saved values, which erase 4 KB at a time, pass under the music. One erase of 64 KB still outlasts the queue: installing an app and updating the system should erase 4 KB at a time while a list plays. [`tests/device/player`](../tests/device/player) measures the erases and the late buffers: 203 erases of 4 KB made one block late, after a stall of 160 ms that is not explained yet.

The parts that need no device:

| Part | Does | Code | Tables | State |
|---|---|---|---|---|
| `machine` | What to do next: connect, wait, pause, skip, give up | 2.0 KB | | 40 B |
| `http` | Status and headers of the server, `ICY 200 OK`, chunks, redirects | 2.3 KB | 0.3 KB | 1.2 KB |
| `icy` | Song names out of the sound | 0.4 KB | | 400 B |
| `playlist` | Entries of `.m3u` and `.pls`, text from strangers made safe | 2.0 KB | 0.1 KB | 12 B |
| `ring` | Network to decoder, one writer, one reader, no lock | 0.2 KB | | 32 KB |
| `resample` | 8 to 48 kHz in, mono 44.1 kHz out | 0.4 KB | 1 KB | 44 B |
| `mix` | Tones over the music, ducking, fades | 0.3 KB | | 4 B |
| `tracks` | The copied list, and pictures of 16 colours drawn as RGB565 | 0.6 KB | | 4.7 KB |
| `url` | An address split for connecting, and the request | 0.5 KB | 0.1 KB | 260 B |

Code is counted by the S3 compiler at `-O2`. On the device side, at `-Os`, the stream task takes 6.2 KB of code, the sound task 3.0 KB, 2.4 KB more than the tone task it replaces, and sharing the card 0.8 KB more in `files.c`.

**Retrying.** A lost stream is tried again after 2 s, then 4, 8 and up to 64 s, ten times in a row, then the player gives up. Only a connection that lasted 30 s resets the count, so a server that accepts and drops at once is never asked faster. Two connections to streams are always at least 1 s apart, and steps settle for 0.3 s, so pressing next five times connects once. A stream that ends plays what it sent and is then a loss too: some stations send a short spoken file to countries they do not serve. A stream paused for 10 s is dropped and starts again at the live point. A paused file keeps its place.

**Names of songs.** The title ends at the first `';`, because titles have quotes inside. It is UTF-8 when it is valid UTF-8 and Windows-1252 otherwise, `\uXXXX` escapes left in by stations are decoded, and control characters become spaces. Empty and `_` mean nothing.

**The ring** holds 32 KB, 2 s at 128 kbit/s and 1.4 s at 192. Servers send several seconds at once when a stream starts, so it is full at once. It only has to bridge stalls of a connection that stays up. A longer gap is a lost connection, and connecting again is better than waiting.

**Changing the rate.** A windowed sinc of 8 taps, Kaiser window with beta 5, cut at half the input rate, in 64 phases taken at the nearest one, Q14. Against exact resampling of a sine at every input rate the signal to error is above 50 dB at a twentieth of the input rate, 44 dB at a fifth and 25 dB at 0.35, where encoders have already cut most of the sound. By the S3 compiler's code an output sample takes 73 instructions, 40 of them the taps through the multiply-accumulate unit, and an input frame 18. At 44.1 kHz only the two channels are added, 7 instructions per frame.

**Mixing.** Under a tone the music goes down 12 dB. Pause, resume and ducking ramp the gain in 5.8 ms, so nothing clicks. Music alone at full gain is not touched, music under a tone takes 10 instructions per sample and a ramp 18.
