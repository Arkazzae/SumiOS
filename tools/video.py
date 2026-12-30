#!/usr/bin/env python3
"""Convert a local video with FFmpeg for the SumiOS Video player."""
import argparse
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import textwrap

PIXELS = 120 * 68 * 2
RATE = 11025
SAMPLES = RATE // 15 * 2
JPEG_MAX = 24576


def subtitles(source):
    def milliseconds(stamp):
        h, m, s, ms = map(int, re.split("[:,.]", stamp))
        if not (h >= 0 and 0 <= m < 60 and 0 <= s < 60 and 0 <= ms < 1000):
            raise ValueError(f"Bad subtitle timestamp {stamp}")
        return ((h * 60 + m) * 60 + s) * 1000 + ms

    if not source:
        return
    previous = -1
    for block in re.split(r"\n[ \t]*\n+", source.read_text(encoding="utf-8-sig").strip()):
        lines = block.splitlines()
        if lines and lines[0].strip().isdigit():
            lines.pop(0)
        if len(lines) < 2 or "-->" not in lines[0]:
            raise ValueError("Expected a time range and text in each SRT cue")
        times = lines[0].split("-->")
        if len(times) != 2 or not all(t.strip() for t in times):
            raise ValueError("Missing or invalid subtitle timestamp")
        start, end = [milliseconds(x.split()[0]) for x in times]
        if start < previous:
            raise ValueError("Put subtitles in chronological order")
        previous = start
        if end <= start:
            raise ValueError("Subtitle ends before it starts")
        text = re.sub("<[^>]+>", "", " ".join(lines[1:]))
        wrapped = textwrap.wrap(" ".join(text.split()), 32, max_lines=2, placeholder="…")
        yield start, end, "\n".join(wrapped).encode("utf-8")


def pictures(pipe):
    # Only the MJPEG stream written by the FFmpeg command below. Scan bytes
    # are stuffed, so FF D9 ends a frame even across pipe reads.
    buf = bytearray()
    while chunk := pipe.read(32768):
        buf.extend(chunk)
        while (end := buf.find(b"\xff\xd9")) >= 0:
            end += 2
            if end > JPEG_MAX or not buf.startswith(b"\xff\xd8"):
                raise ValueError("Invalid or oversized JPEG frame. Increase --quality to 8 or 12")
            yield bytes(buf[:end])
            del buf[:end]
        if len(buf) > JPEG_MAX:
            raise ValueError("Oversized JPEG frame. Increase --quality to 8 or 12")
    if buf:
        raise ValueError("Incomplete JPEG frame")


def mux(file, sound, video, fps, cues):
    # Each record carries the exact PCM interval between consecutive frame
    # boundaries. The trailing offset table costs one read only on a seek.
    offsets = bytearray()
    file.write(bytes(16))
    cue = next(cues, None)
    for i, jpeg in enumerate(pictures(video)):
        while cue and cue[1] * fps <= 1000 * i:
            cue = next(cues, None)
        text = cue[2] if cue and cue[0] * fps <= 1000 * i else b""
        count = 2 * (((i + 1) * RATE // fps) - (i * RATE // fps))
        if file.tell() + 8 + count + len(text) + len(jpeg) + len(offsets) >= 2**32:
            raise ValueError("Clip too large for FAT32")
        offsets.extend(struct.pack("<I", file.tell()))
        file.write(struct.pack("<HH", len(jpeg), len(text)))
        file.write(sound.read(count).ljust(count, b"\0"))
        file.write(text)
        file.write(jpeg)
    if not offsets:
        raise ValueError("No video frames")
    index = file.tell()
    file.write(offsets)
    file.seek(0)
    file.write(struct.pack("<4sIII", b"SVI2", fps, len(offsets) // 4, index))


def convert(source, dest, silent=False, *, fps=24, quality=5, srt=None, legacy=False):
    if (source.resolve() == dest.resolve() or dest.suffix.lower() != ".svi" or
            (srt and srt.resolve() == dest.resolve())):
        raise ValueError("Choose a separate .svi output file")
    if not 15 <= fps <= 60 or not 2 <= quality <= 31:
        raise ValueError("Choose 15 to 60 fps and JPEG quality 2 to 31")
    if legacy and srt:
        raise ValueError("Subtitles need Video 2.0")
    args = ["ffmpeg", "-nostdin", "-loglevel", "error", "-i", str(source.resolve())]
    with tempfile.TemporaryDirectory(dir=dest.parent) as temp:
        pcm = Path(temp) / "audio.pcm"
        out = Path(temp) / "clip.svi"
        if not silent:
            track = subprocess.check_output(
                ["ffprobe", "-loglevel", "error", "-select_streams", "a:0",
                 "-show_entries", "stream=index", "-of", "csv=p=0", str(source.resolve())])
            silent = not track.strip()
        if silent:
            pcm.touch()
        else:
            subprocess.run([*args, "-map", "0:a:0", "-ac", "1", "-ar", str(RATE),
                            "-af", "aresample=async=1:first_pts=0", "-f", "s16le", str(pcm)],
                           check=True)
        if legacy:
            filters = ("fps=15:start_time=0,scale=120:68:force_original_aspect_ratio=decrease,"
                       "pad=120:68:(ow-iw)/2:(oh-ih)/2,format=rgb565le")
            codec = ["-f", "rawvideo"]
        else:
            filters = (f"fps={fps}:start_time=0,scale=240:135:force_original_aspect_ratio=decrease,"
                       "format=yuv444p,pad=240:135:(ow-iw)/2:(oh-ih)/2,format=yuvj420p")
            codec = ["-c:v", "mjpeg", "-q:v", str(quality), "-huffman", "default",
                     "-threads", "1", "-f", "image2pipe"]
        with pcm.open("rb") as sound, out.open("wb") as file, subprocess.Popen(
                [*args, "-map", "0:v:0", "-vf", filters, *codec, "-"],
                stdout=subprocess.PIPE) as video:
            try:
                if legacy:
                    file.write(b"SVI1")
                    while frame := video.stdout.read(PIXELS):
                        if len(frame) != PIXELS or file.tell() + PIXELS + SAMPLES >= 2**32:
                            raise ValueError("Incomplete frame or clip too large for FAT32")
                        file.write(frame)
                        file.write(sound.read(SAMPLES).ljust(SAMPLES, b"\0"))
                    if file.tell() == 4:
                        raise ValueError("No video frames")
                else:
                    mux(file, sound, video.stdout, fps, subtitles(srt))
            except BaseException:
                video.kill()
                raise
            if video.wait():
                raise ValueError("Cannot decode video")
        os.replace(out, dest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("dest", type=Path)
    parser.add_argument("--silent", action="store_true", help="Discard the audio track")
    parser.add_argument("--legacy", action="store_true", help="Video 1.x, 120x68 at 15 fps")
    parser.add_argument("--fps", type=int, default=24, help="Video 2.0 frame rate, 15 to 60")
    parser.add_argument("--quality", type=int, default=5, help="JPEG quantizer, 2 best to 31 smallest")
    parser.add_argument("--srt", type=Path, help="Include UTF-8 SubRip subtitles")
    args = parser.parse_args()
    try:
        convert(**vars(args))
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
