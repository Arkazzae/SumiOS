#!/usr/bin/env python3
"""Convert a local video with FFmpeg to SVI1 for the Cardputer."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

PIXELS = 120 * 68 * 2
SAMPLES = 11025 // 15 * 2


def convert(source, dest, silent=False):
    if source.resolve() == dest.resolve() or dest.suffix.lower() != ".svi":
        raise ValueError("Choose a separate .svi output file")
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
            subprocess.run([*args, "-map", "0:a:0", "-ac", "1", "-ar", "11025",
                            "-af", "aresample=async=1:first_pts=0", "-f", "s16le", str(pcm)],
                           check=True)
        filters = ("fps=15:start_time=0,scale=120:68:force_original_aspect_ratio=decrease,"
                   "pad=120:68:(ow-iw)/2:(oh-ih)/2,format=rgb565le")
        with pcm.open("rb") as sound, out.open("wb") as file, subprocess.Popen(
                [*args, "-map", "0:v:0", "-vf", filters, "-f", "rawvideo", "-"],
                stdout=subprocess.PIPE) as video:
            file.write(b"SVI1")
            while frame := video.stdout.read(PIXELS):
                if len(frame) != PIXELS or file.tell() + PIXELS + SAMPLES >= 2**32:
                    raise ValueError("Incomplete frame or clip too large for FAT32")
                file.write(frame)
                file.write(sound.read(SAMPLES).ljust(SAMPLES, b"\0"))
            if video.wait() or file.tell() == 4:
                raise ValueError("Cannot decode video")
        os.replace(out, dest)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("dest", type=Path)
    parser.add_argument("--silent", action="store_true", help="Discard the audio track")
    args = parser.parse_args()
    try:
        convert(args.source, args.dest, args.silent)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
