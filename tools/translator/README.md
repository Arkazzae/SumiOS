# Translator for SumiOS

An experimental offline Polish ↔ English translator for the Cardputer ADV.
[engine.c](engine.c) runs the two pinned [Firefox Translations](https://github.com/mozilla/translations)
models in C. Once the files are on the card, the app
can translate new text without a computer or a network. It saves no history.

This is an independent inference implementation for a specific pair of Bergamot models.
It does not include the Firefox or Marian runtime. The prototype is separate from the Store.

## Try it

Run from the root of SumiOS. The first command uses Python 3 and the standard library.
It downloads the models into `build/translator/cache` and verifies the uncompressed
files against the digests in [prepare.py](prepare.py). Run again from the cache offline.

```sh
python3 tools/translator/prepare.py --q4
mkdir -p build/sim/translator/card
cp -R build/translator/card/translator build/sim/translator/card/
node tools/sim/sim.mjs tools/translator
```

Open the local address the simulator prints. Try **Czy mogę zapłacić kartą?**
Press **Enter** to translate. While the answer grows, **Esc** cancels and keeps your
input. On a completed answer, **↑** and **↓** scroll, **Esc** edits the original and
typing starts a new sentence. **Tab** changes direction. If a finished translation
fits the input, Tab also moves it there. Esc clears the input, then exits.

For the device, put [Xtensa GCC 15.2 on PATH](../../docs/first-app.md#6-make-the-package).
For a manual offline install, build the standalone translator.

```sh
python3 tools/apps/build.py --out build/translator/package tools/translator
mkdir -p build/translator/card/apps
cp build/translator/package/translator.app build/translator/card/apps/
```

Copy the contents of `build/translator/card/` onto an existing FAT32 microSD card.
The files are `/apps/translator.app` and `/translator/{vocab.bin,plen.net,plen.lex,enpl.net,enpl.lex}`.
Use the [outside app setting](../../docs/pl/apps.md#apki-spoza-sumios), close the Portal
and open Translator. SumiOS uses the [large app block](../../docs/reference/app.md#os_memory)
for the model workspace, so music and networking stop while the app runs.

Omit `--q4` to keep the original 8-bit matrix weights. Use `--pair pl-en` or
`--pair en-pl` for one direction. Use `--out PATH` for a different model directory.
Each invocation replaces the selected model files in that directory. Version 0.2
also reads the files from 0.1. Install the new app together with the regenerated
models to get the full reduction in reads. The 0.1 app cannot open the new layout.

## Choosing models on the device

The optional [model manager](models/app.c) is a second, small app. Install
`mtmodels.app` and `translator.app` in `/apps`. With the translator's input
empty, press **↓** to open Models, or launch Translation models directly.
**Tab** swaps the direction, **↑** and **↓** select Q4 or INT8. The size is
the estimated missing data on this card. **Enter** verifies local files, fetches
missing or corrupt ones and activates that choice. **Esc** cancels a download.
After success, **Esc** returns to the translator when launched from there.
Opening another app closes the translator, so the input is cleared.

The two apps share only files on the card. The translator hands over an empty
`.smt` file indicating the direction. SumiOS releases the [large memory block](../../docs/reference/app.md#os_memory)
before the manager uses Wi-Fi. Only the manager requests internet access, for
`arkazzae.github.io`. It never receives the sentence. Both supported directions
and both precisions are pinned in the app. A new model family needs a new build.

| Selected model | First direction on a blank card | Other direction, same precision | Extra weights for an installed direction |
| --- | ---: | ---: | ---: |
| Q4 | 30.1 MB | 29.0 MB | 12.7 MB |
| INT8 | 37.3 MB | 36.3 MB | 19.9 MB |

The manager checks the SHA-256 of every required file, including those already
on the card. It keeps whole verified files after cancellation. A partial file
restarts on retry. It sets `/translator/mt2/plen.use` or `enpl.use` last, using
the [atomic file replacement](../../docs/reference/files.md#os_open) in the SDK.
Both precisions can stay installed. Each direction falls back to the original
manual layout when it has no selection. Manual files stay in place and are
separate from managed files under `/translator/mt2/`.

## Release assets and offline bundles

From the repository root, with the compiler on PATH, build the assets and apps.
These commands work locally and publish nothing.

```sh
python3 -B tools/translator/assets.py
python3 tools/apps/build.py --out build/translator/package tools/translator tools/translator/models
python3 -B tools/translator/bundle.py all
```

Extract the resulting `build/translator/translator-pl-en-all.zip` at the card
root to test all four choices offline. It includes both apps, the seven shared
files (98.9 MB total), and defaults to Q4 for both directions. Replace `all`
with `q4` or `int8` for one precision, or `lite` for just the apps and sources.
The lite package requires an existing installation or the public mirror.

To enable online installs, the repository owner needs to publish the nine
files from `build/translator/release-models/` as individual assets of the public
GitHub release `translator-models-v2`. Keep that tag separate from firmware tags
and omit the Latest designation. Include the MPL 2.0 notice, the Mozilla
source link below and `models-source.zip` in the release. The source archive
contains the converter and upstream locations. No model weights belong in Git.

The [Pages workflow](../../.github/workflows/pages.yml) on main detects this
release and stages a copy under `/SumiOS/models/mt2/`. Run Pages again if
the release was published before the workflow change. Release downloads
can redirect to a signed URL longer than the [512-byte limit](../../targets/s3/svc/rules.h).
The Pages job checks each asset against [catalog.h](models/catalog.h) and
splits it into 512 KiB parts. The device streams each part in 16 KiB buffers,
with one [request deadline](../../docs/reference/http.md#os_http_stream) per part.
Only a maintainer preparing new trusted exports should run `assets.py --pin`.
Review its diff and version the tag, URL and card directory together for new data.

### Test a staged download

The simulator does not use real Wi-Fi. This integration test uses real model
files and local HTTP stubs. It checks both directions, cancellation, short and
damaged responses, offline switching, insufficient storage and repair.

```sh
python3 -B tools/translator/assets.py --stage build/translator/site
cc -std=c17 -O2 -Wall -Wextra -Werror -Icomponents/gfx/include -Isdk/include \
  tools/translator/models/download.c tools/translator/models/hash.c \
  tools/translator/models/test.c -o build/translator/check-models
runner="$PWD/build/translator/check-models"
site="$PWD/build/translator/site"
scratch=$(mktemp -d)
(cd "$scratch" && "$runner" "$site")
```

## Limits and speed

- One short sentence, up to 96 UTF-8 bytes and 19 input pieces plus the end marker.
  A piece can be a word, part of a word or punctuation. Output stops after 40 pieces.
- The tokenizer uses the shared SentencePiece unigram vocabulary and folds spaces.
  It omits Unicode normalization and byte fallback. Unsupported characters give an error.
- The decoder uses greedy selection from the lexical shortlist and the source pieces.
  It can miss endings, repeat phrases or return inaccurate translations. For example,
  the 8-bit version repeated the greeting for “Dzień dobry!” in a host test.
  The optional 4-bit conversion can change the translation.
- Both directions use 59.2 MB on the card with Q4 or 73.6 MB with 8-bit
  weights. The large RAM block stays at 186 KiB. The UI shows logical megabytes
  read and elapsed seconds. Expect delays on physical microSD cards.

### Comparison with version 0.1

The host runner translated [50 fixed inputs](benchmark.py), 25 in each direction.
All outputs, piece counts and final statuses matched the previous engine and files
at the same precision. This checks for regressions and says little about accuracy.

| Model | Card space (0.1 → 0.2) | Total bytes read, 0.1 | Total bytes read, 0.2 | Reduction |
| --- | ---: | ---: | ---: | ---: |
| Q4 | 55.5 → 59.2 MB | 1,620,431,360 | 1,376,679,936 | 15.04% |
| 8-bit | 72.0 → 73.6 MB | 2,846,618,112 | 2,285,979,648 | 19.69% |

For “Gdzie jest najbliższy dworzec?” → “Where is the nearest station?” the Q4
host read dropped from 37,746,176 to 31,947,264 bytes. In a separate ESP32-S3 QEMU
run of this example, the Xtensa cycle counter delta fell from 82,689,970 to
50,533,698 with instruction counting enabled (`-icount shift=0,sleep=off`).
That run used the packaged engine object with memory-backed files. Neither this
counter nor the simulator's display clock measures latency on a Cardputer.
The physical card also incurs seek, sector and FAT overhead. Extra seeks can
reduce the benefit, and the number of skipped columns depends on the sentence.

## How it fits

The shared vocabulary is sorted by UTF-8 bytes. The first key on each page
forms a 48,128-byte padded index. The engine finds the pages that can contain
substrings of the input, then reads them in ascending order. Each record keeps
its original SentencePiece ID and score for unigram segmentation.

The converter orders matrices by operation. Most weights are streamed in tiles
that expand to 12 KiB. Q4 uses a minimum, a range and 16 bytes of packed indices
per 32 weights. A lookup table supplies the rounded offsets for each range.
Dense projections share weights between four positions and work on two output
channels at a time. The encoder's second feed-forward projection tests each ReLU
value once per eight output channels. Accumulators keep their original float order.

The decoder's second feed-forward matrix uses one sector per input column.
The converter restores the exact Q4 rounded values before transposing this matrix.
Each sector holds 384 signed bytes and 128 padding bytes. The extra space lets
the reader skip runs of zero activations, including during repeated decoder steps.

The six encoder layers reuse the tokenizer workspace. Cross-attention keys and
values for the four decoder layers then replace the encoder workspace. Each is
the upper half of a rounded float. The four recurrent cells persist across steps.
The engine caches candidate vectors in unused context and input rows. The cache
lasts for one translation. Each vocabulary ID also has a 512-byte record on the
card containing its embedding, bias, text and candidate IDs.

## Host checks

Prepare both directions first. The runner exercises the same C engine with read-only
files, including cancellation, damaged headers, failed seeks, card removal and boundary cases.

```sh
cc -std=c17 -O2 -Wall -Wextra -Werror -Icomponents/gfx/include -Isdk/include \
  tools/translator/engine.c tools/translator/test.c -lm -o build/translator/test
(cd build/translator/card && ../test)
(cd build/translator/card && ../test pl-en 'Gdzie jest najbliższy dworzec?')
(cd build/translator/card && ../test en-pl 'How are you?')
python3 tools/translator/benchmark.py build/translator/test build/translator/card
```

Append `--compare OLD_RUNNER OLD_CARD` to the last command to compare against
a saved runner and its card directory at the same precision. The benchmark exits
with an error if a translation, piece count or final status changes.

The [model registry](https://storage.googleapis.com/moz-fx-translations-data--303e-prod-translations-data/db/models.json)
lists these releases as `base-memory`. Mozilla publishes the [model files](https://github.com/mozilla/translations#firefox-translations)
under [MPL 2.0](../../LICENSES/Mozilla-CA-MPL-2.0.txt). The source URLs, digests and
layout conversion are in [prepare.py](prepare.py). Model binaries stay under `build/`.
