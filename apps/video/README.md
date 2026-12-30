# Video 2.0

Run `python3 tools/video.py input.mp4 output.svi` with FFmpeg and ffprobe installed.
Copy the result to `/video` on a FAT32 card. The default is 240 × 135 at 24 fps.

- `--fps 30` changes the target cadence. The converter accepts 15 through 60.
- `--quality 8` reduces the data per frame. The default JPEG quantizer is 5.
  If a frame exceeds 24 KiB the converter stops without replacing the destination.
- `--srt input.srt` embeds UTF-8 subtitles. Plain text, at most two lines of
  32 characters per cue. The converter shortens longer cues.
- `--silent` fills the audio track with zeros.
- `--legacy` writes 120 × 68 SVI1 at 15 fps for older players.

## Playback and measurement

Enter opens the selection. Leaving a film remembers its position until another
film takes its place. Press 0 to start over, arrows to skip five seconds, Space
to pause, M to mute, S to hide subtitles and Esc to return to the list.

Opening an SVI file from Files starts playback immediately. Esc takes you
back to that file in Files. A clip outside `/video` has a separate bookmark
that remembers its full path, so it leaves the position of the last clip in
`/video` alone.

F shows the number of new frames drawn per second over the last interval of
at least one second. Repainting a paused frame or retrying sound does not
advance this counter. The player keeps frames in order even when playback
slows down.

Press B in the list for an uncapped run from the beginning. It reads the same
packets, decodes and displays every frame and leaves the audio device off.
B again finishes early. At the end, the screen shows the average frame rate
over the run. Enter returns to the list. The benchmark leaves the bookmark
alone. Only a run on the device includes its SD, CPU and LCD costs. The host
stage advances a virtual clock.

## SVI2 on disk

Integers are little-endian. A 16-byte header holds the four bytes `SVI2`,
then the frame rate, frame count and byte offset of the index as uint32.
The index occupies the end of the file, one absolute uint32 packet offset per
frame. Only seeking or resuming needs it. Each packet holds, in order,

1. JPEG length and subtitle length as two uint16 values.
2. Signed 16-bit mono PCM at 11025 Hz. Frame i starts at sample
   floor(i × 11025 / fps) and ends just before the start of frame i + 1.
3. Up to 256 bytes of UTF-8 subtitle text for this frame, without a terminator.
4. A complete baseline JPEG up to 24576 bytes. FFmpeg supplies one interleaved
   YCbCr 4:2:0 scan with standard table selectors and no restart markers.

The player keeps one compressed packet. It converts 16 × 16 tiles directly
into the app surface, clipping the last row of tiles to the visible height.
The file browser instead samples the first image at six-pixel intervals.
