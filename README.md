# Mecari

Mecari is a C++20 Japanese pronunciation and pitch-accent predictor.

Mecari runs entirely on the CPU, is thread-safe, and its models can be
memory-mapped.

Mecari is a structured-perceptron that predicts the highest-scoring path in a
lattice produced from a lexicon and semiotic and OOV generators. Mecari is not a
morphological analyzer, it does not use or predict morphological features, such
as part-of-speech tags. This enables Mecari to be trained from data sources that
only have pronunciation annotations. Moreover, Mecari can be trained from
partially annotated data. Token boundaries are not annotated, instead all
training data is first retokenized using a [Mecab]-like model constrained by the
annotated pronunciations. Pronunciation annotations of various standards are
supported, e.g. とうきょう or とーきょー, via [fuzzy matching and alignment]. This
approach to data preparation was announced in a [presentation] at the NLP2024
JLR Workshop.

Mecari is trained using an online learning algorithm ([AROW]+[FOBOS]), making it
possible to take a released Mecari model and continue training it on custom
data.

Mecari is powered by data structures and algorithms from [Subako NLP], a
general-purpose NLP kitchen sink library.

[Mecab]: https://github.com/taku910/mecab
[presentation]: https://jedworkshop.github.io/JLR2024/materials/b-2.pdf
[AROW]: https://papers.nips.cc/paper/3848-adaptive-regularization-of-weight-vectors.pdf
[FOBOS]: http://www.aclweb.org/anthology/P/P09/P09-1054.pdf
[Subako NLP]: https://github.com/google/subako-nlp
[Fuzzy matching and alignment]: mecari/fuzzy_pron/README.md

## Features

-   Joint tokenization (SUW) and pronunciation prediction over a Japanese text
    lattice using linear structured-perceptron models.
-   Japanese pitch-accent phrase boundary and accent nucleus prediction using a
    trellis with Viterbi search.
-   Semiotic class verbalization for numbers, dates, times, fractions, ratios,
    monetary amounts, and counter suffixes.
-   Foreign-script to kana conversion.

## Models

Trained models can be found in Releases. The training data for these models is
not open-source but the trained models are available under the Apache 2 license.
All models target Tokyo Standard Japanese (標準語).

Mecari models are released in 5 variants

Model                       | C++ Analyzer class
--------------------------- | ------------------
`mecari_readings_pitch.bin` | `JapaneseAnalyzerLinear<JapaneseLatticeMecari>`
`mecari_readings.bin`       | `JapaneseAnalyzerLinearPronOnly<JapaneseLatticeMecariPronOnly>`
`mecari_prons_pitch.bin`    | `JapaneseAnalyzerLinear<JapaneseLatticeMecari>`
`mecari_prons.bin`          | `JapaneseAnalyzerLinearPronOnly<JapaneseLatticeMecariPronOnly>`
`mecari_tenji.bin`          | `JapaneseAnalyzerLinearPronOnly<JapaneseLatticeMecariPronOnly>`

`readings`, `prons`, and `tenji` refer to the following pronunciation
representation differences:

Text         | `readings` | `prons` | `tenji`
:----------- | :--------- | :------ | :------
東京           | とうきょう      | とーきょー   | とーきょー
平成           | へいせい       | へーせー    | へいせい
は (particle) | は          | わ       | わ
へ (particle) | へ          | え       | え
を (particle) | を          | お       | を

Models with `pitch` in the name also predict pitch accent phrase boundaries and
down pitch positions.

These models are quantized to an 8-bit codebook and have 25% of the smallest
absolute value weights pruned. This has almost no impact on accuracy thanks to
using a margin bonus in training.

The `prons` models can be used for TTS, `readings` models produce traditional
furigana, and `tenji` models produce Braille-compatible readings (used by the
[Tenji](https://github.com/google/tenji) project).

The output of all these models is Hiragana (mecari/japanese_util.h provides a
`mecari::japanese_util::ToKatakana` function for conversion).

### Auxiliary models

The following auxiliary models are also released:

1.  `mecari_pron_aligner.bin` - a model for fine-grained kanji-to-pronunciation
    alignment. Mecari uses short-unit words (SUWs) and this model can be used to
    get a more fine-grained alignment. This model can also be used to convert
    kanji+reading to pronunciation. See
    [mecari/pron_converter/README.md](mecari/pron_converter/README.md).

2.  `mecari_foreign_to_kana.bin` - a model for converting foreign script to
    kana, trained mostly on Latin script data. This model is embedded in all
    Mecari models except `mecari_tenji.bin` and is also provided as a separate
    file for standalone use. See
    [mecari/foreign_script/foreign_to_kana/README.md](mecari/foreign_script/foreign_to_kana/README.md).

## Web Demo

Try the interactive client-side WebAssembly demo at
[https://google.github.io/mecari/](https://google.github.io/mecari/), or see
[`mecari/web_demo/README.md`](mecari/web_demo/README.md) for instructions on
building and running it locally with Bazel.

## Building and Testing

Mecari uses [Bazel](8 or later, Bzlmod). Because Mecari depends on [Gloop],
native builds enforce [Gloop's support matrix][Gloop support] at compile time:

-   64-bit Linux (`x86_64` or `ARM64`, e.g., Debian 13+ or Ubuntu 24.04+)
-   Linux kernel headers >= 6.6
-   glibc >= 2.39
-   Clang >= 22 with C++20 (`.bazelrc` sets `-std=c++20`, `-funsigned-char`, and
    `-fno-exceptions`)
-   `libc++` >= 22 (`libstdc++` is not supported)

### Running Tests

Inside Gloop's prebuilt Linux CI container (see
[`.github/workflows/tests.yml`](.github/workflows/tests.yml)), Clang and a
matching `libc++` are preconfigured automatically:

```bash
bazel test //...
```

On a host Linux machine (for example, Debian 13 where the default `clang`
package is Clang 19), install Clang 22+ and `libc++` 22+ and configure both
target and host builds to use them:

```bash
CC=clang-22 CXX=clang++-22 bazel test //... \
  --cxxopt=-stdlib=libc++ --linkopt=-stdlib=libc++ \
  --host_cxxopt=-stdlib=libc++ --host_linkopt=-stdlib=libc++
```

If the system's shared `libc++.so` is older than 22 (such as Debian 13's
`libc++` 19 alongside LLVM 22 packages), dynamic linking against it fails. Point
`--linkopt` and `--host_linkopt` at the LLVM 22+ library directory (`-L` and
`-Wl,-rpath`), link `libc++` statically, or build inside the CI Docker image
from [`.github/workflows/tests.yml`](.github/workflows/tests.yml).

The web demo test (`//mecari/web_demo:ruby_renderer_test`) runs Jasmine in
headless Chromium and requires `chromium-headless-shell` and `node-jasmine`. To
run only the C++ tests without those packages:

```bash
bazel test -- //... -//mecari/web_demo:ruby_renderer_test
```

### Running Binaries

The Bazel Central Registry `icu` module loads ICU data (`icudt*.dat`) at runtime
via Bazel's runfiles library. Run built binaries with `bazel run` so Bazel sets
up the runfiles environment automatically:

```bash
bazel run --config=opt //mecari:mecari_analyze_main -- \
  --model=/path/to/mecari_readings_pitch.bin
```

If you invoke a binary under `bazel-bin/` directly outside Bazel, ICU's runfiles
lookup crashes with a segmentation fault unless `RUNFILES_DIR` is set to the
binary's `.runfiles` directory:

```bash
RUNFILES_DIR=$PWD/bazel-bin/mecari/mecari_analyze_main.runfiles \
  ./bazel-bin/mecari/mecari_analyze_main \
  --model=/path/to/mecari_readings_pitch.bin
```

[Bazel]: https://bazel.build/
[Gloop]: https://github.com/abseil/gloop
[Gloop support]: https://github.com/abseil/gloop#support-policy-and-matrix

## History

Mecari was developed by [Taku Kudo](https://github.com/taku910) and
[Gleb Mazovetskiy](https://github.com/glebm) primarily between 2019-2020, with
contributions from other Google employees (notably Yide Liu who designed the
pitch accent prediction features).

Mecari is named after the Mekari Shrine (和布刈神社).

## Disclaimer

This is not an official Google Product.

## License

Unless explicitly noted otherwise, everything is released under the Apache2
license.

See the LICENSE file for the full license text.
