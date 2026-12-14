# Third-party sources and assets

PiJava project-owned code is licensed under **GPL-3.0-or-later**; see [LICENSE](LICENSE). That choice does not replace any third-party notice or grant a later-version option where the original file does not have one. Original per-file notices prevail. The source snapshot includes separate font and interface-header components under the terms below.

## Included code and headers

| Paths | Original terms and attribution | Source / retained notice |
| --- | --- | --- |
| `java/javax/microedition/m3g/` FreeJ2ME-derived files and matching `romfs/classes/javax/microedition/m3g/` | GPL-3.0-or-later, as stated in original FreeJ2ME file headers. Project adapter files retain their own notices. | [FreeJ2ME-Plus](https://github.com/TASEmulators/freej2me-plus), commit `ca8e8e667a8d5da80f12693465da722793e1aaf3`; [provenance](licenses/FreeJ2ME-plus-M3G-provenance.txt), [GPL text](licenses/FreeJ2ME-plus-GPL-3.0.txt). |
| `src/third_party/stb_image.h` v2.30; used by `src/jpeg_decoder.h` | Sean Barrett and other credited contributors; MIT option of MIT / public-domain dual license. | [Pinned upstream header](https://raw.githubusercontent.com/nothings/stb/2c980bb59875b0d32144a71867fbdebb2f77cd20/stb_image.h); [notice, hash and full options](licenses/STB-IMAGE.txt). The wrapper is project code; it does not change stb's license. |
| `src/third_party/stb_truetype.h` v1.26 | Sean Barrett and other credited contributors; MIT option of MIT / public-domain dual license. | [Pinned upstream header](https://raw.githubusercontent.com/nothings/stb/6e9f34d5429cf16790ec43c9bac3f1ee4ad1f760/stb_truetype.h); [notice, hash and full options](licenses/STB-TRUETYPE.txt). |
| `src/puff.c`, `src/puff.h` v2.3 (2013-01-21) | Copyright 2002–2013 Mark Adler; zlib-style permission and its three restrictions. | [zlib upstream puff](https://github.com/madler/zlib/tree/master/contrib/puff); complete original notice remains in `src/puff.h` and is repeated in [PUFF.txt](licenses/PUFF.txt). |
| `third_party/ffmpeg_headers/`, except the four GPL headers below and generated `avconfig.h` / `ffversion.h` | FFmpeg authors named in each file; LGPL-2.1-or-later. | FFmpeg 7.1 public headers recovered from `switch-ffmpeg 7.1-5`; original and distributed-file hashes (include paths rewritten to relative paths, declarations unchanged) in [MANIFEST.json](third_party/ffmpeg_headers/MANIFEST.json). [LGPL 2.1 text](licenses/FFmpeg-LGPL-2.1.txt), [upstream release](https://ffmpeg.org/releases/ffmpeg-7.1.tar.xz). |
| `third_party/ffmpeg_headers/libavutil/hwcontext_nvtegra.h`, `nvtegra.h` | Copyright 2024 averne; GPL-2.0-or-later. | Original notices retained; SDK-specific headers covered by the same manifest. [GPL 2 text](licenses/GPL-2.0.txt). |
| `third_party/ffmpeg_headers/libavutil/nvhost_ioctl.h` | Copyright 2016–2020 NVIDIA CORPORATION; GPL-2.0-or-later. | Original notice retained; [GPL 2 text](licenses/GPL-2.0.txt). |
| `third_party/ffmpeg_headers/libavutil/nvmap_ioctl.h` | Copyright 2009–2020 NVIDIA CORPORATION; **GPL-2.0-only**. No later-version option is asserted. | Original notice retained; [GPL 2 text](licenses/GPL-2.0.txt). This separately retained interface header is not relicensed by the root license. |
| `third_party/ffmpeg_headers/libavutil/avconfig.h`, `ffversion.h` | Generated FFmpeg configuration/version declarations; retained verbatim with the SDK header set. | Generated-file notices and manifest retained. |

## Fonts and generated forms

| Distributed form | Input / derivation | Original terms and source |
| --- | --- | --- |
| `src/font8x8_basic.h` | Daniel Hepper font8x8, based on Marcel Sondaar / IBM public-domain VGA fonts. | Public domain as stated in its original header; [upstream font8x8](https://github.com/dhepper/font8x8). Original header notice remains. |
| `src/latin16.h` | Inherited 95 ASCII glyphs. Read-only comparison against the bundled Unifont source matches every glyph after expanding each 8-bit row to a left-aligned 16-bit row, dropping the first row and padding one final zero row (space is all zero). | Unifont font terms below. This correspondence establishes the bitmap source family; no original generator or historical input version is claimed. |
| `romfs/font/cjk16.bin` | `tools/rebuild_cjk16.py` restores complete U+2E80–U+9FFF glyph rows from pinned `third_party/unifont/unifont-16.0.04.hex.gz`; legacy codepoints and non-CJK records are retained. | [Bundled source provenance](third_party/unifont/README.txt) and [complete original license](third_party/unifont/LICENSE.txt). Unifont font glyphs are dual-licensed under SIL OFL-1.1 or GPL-2.0-or-later with the font embedding exception; the upstream jiskan16 exceptions are public domain. Neither choice is replaced by PiJava's root GPL. Legacy non-CJK transformation provenance is described below. |
| `romfs/font/small12.bin`, non-ASCII glyphs | `tools/rebuild_small12.py` packs the included `third_party/small12/wenquanyi_9pt.bdf.gz` (WenQuanYi Bitmap Song 0.9.9.8, 9pt/12px); source glyphs outside the fixed cell remain fallback cases. | Copyright 2004–2010 WenQuanYi Project Board of Trustees and Qianqian Fang; **GPL v2 with font embedding exception**, as stated in the BDF. Do not infer a later-version option. [Authors](third_party/small12/WQY-AUTHORS.txt), [GPL text](third_party/small12/WQY-COPYING.txt), original attribution and license declaration in the compressed BDF; [source details](third_party/small12/README.txt). |
| `romfs/font/small12.bin`, ASCII U+0020–U+007E | Same packing script, `third_party/small12/6x12.bdf.gz` X11 Misc Fixed. | BDF copyright field: “Public domain terminal emulator font. Share and enjoy.” [Source details](third_party/small12/README.txt). |
| `romfs/ui/history-font.otf` | Noto CJK subset renamed PiJava History for the play-history display. | SIL Open Font License 1.1. [Copyright and license](third_party/history-font/COPYRIGHT.txt) · [Source and subset hashes](third_party/history-font/SOURCE.json). |

Unifont's exact pinned input hash is `f9c8c7802453f47be02677176aeac2342ee96d354fad7a26cedcce48e68e1d9f`. Its original dual-license text is retained in full, including the GPL font exception, OFL 1.1 and public-domain jiskan16 statement. WenQuanYi's full BDF attribution comments and all original license files remain in this repository.

The inherited `cjk16.bin` non-CJK portion was not completely regenerated. Read-only comparison establishes correspondence for 21,422 of 21,425 records with the pinned Unifont input, including exact bitmaps, the historical row shift, halfwidth expansion and doubled ASCII/Latin or punctuation aliases. Three inherited glyphs (U+FF02, U+FF06 and U+FFE6) do not match the checked transformations; their exact historical input/version remains unrecorded. This is a provenance limitation, not a new license grant. The source snapshot preserves all bitmap bytes.

## Artwork and fixture provenance

- `src/host_dialog_icons.h` contains nine 24 px More Settings alpha masks inherited unchanged from the supplied PiJava menu-r4 project source (SHA-256 `bc90d7feeaf97635ab483cb5d1682fb3696019c2025e9b8da49a94bbc5028edd`). The header identifies the original More Settings preview; it contains no separate upstream attribution.

- `assets/app-logo.png` is the exact PiJava logo supplied and selected by the maintainer on 2026-10-25. `assets/icon.png` and `assets/icon.jpg` are deterministic size/format derivatives, generated by `tools/render_icon.py`. It replaces the historical phone logo; no claim of third-party trademark ownership is made. See `assets/LOGO.md`.
- `assets/phone-skins/phone-{black,blue,ivory}.png` and `romfs/skins/phone-*.skin` descend from the existing phone concept artwork. Baseline `docs/RELEASE-0.1.85.md` records use of image generation to remove the game image from the concept; `assets/phone-skins/README.md` and `packed-assets.json` preserve packing geometry and input/output hashes. This records the production process, not a claim that every reference image was independently authored by this project.
- The newer `assets/phone-skins/controller-*.png` and `assets/keymap/pro-controller.png` were prepared using built-in image generation from user-provided reference images to remove labels and extract transparent artwork. Their packed derivatives are `romfs/skins/controller-*.skin` and `romfs/ui/pro-controller.rgba`; source/output hashes and geometry remain in the adjacent JSON files. No ownership of depicted hardware designs or trademarks is claimed.

## External build dependencies and release scope

libnx and deko3d are external Switch toolchain dependencies. [libnx license](licenses/libnx.txt) · [deko3d license](licenses/deko3d.txt)

The historical NRO/NSP releases used a GPL-configured Switch FFmpeg package. Their dependency source archives, patches, recipes, and notices are indexed in [docs/DEPENDENCY-SOURCES.md](docs/DEPENDENCY-SOURCES.md).

KeyUI6 removed the editor phone reference image and the former public generic replacement. Neither is present in this source revision or the corresponding NSP. Selectable runtime phone-style skins are separate assets and retain the provenance above.
