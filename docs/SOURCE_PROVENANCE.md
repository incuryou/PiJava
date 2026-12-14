# Public source provenance

## 0.2.130-R53-f3d-V8-menu-r4-fit12

This public tree starts from [73557310](https://github.com/incuryou/PiJava/commit/73557310c2b56da274a1a771a4f67d694738e1e2) and carries the production code from fit12 source revision `fe7197fd60ccd47ff3e49715cef4cc33cb9a0285` (an engineering revision, not a public GitHub commit). The incoming source archive SHA-256 is `2fefb0e02311ee9cc820818ad109e3f5e1baf25deaaab6269f26a4d640a745f2`. This is not the digest of the curated public ZIP.

The public tree retains the project's license files, third-party notices, build inputs, and public guides. It imports the runtime changes, matching fragment shader, build and verification tools, plus synthetic pause and controller regressions. It excludes private handoff notes, release logs, internal benchmarks and unrelated fixtures. Text files use the repository's LF convention; binary inputs are unchanged from fit12. The Java sources and frozen classes already matched the public base.

### Reproduction and package identity

The six package versions in [the native dependency index](DEPENDENCY-SOURCES.md) also match the fit12 SDK package inventory. The [existing dependency source supplement](https://github.com/incuryou/PiJava/releases/download/v0.2.114-keyui6-gpuf5-save1/PiJava-native-dependency-sources.zip) is separate from the application source. These libraries were not independently rebuilt from upstream source.

The GPU build uses `python3 -B tools/build.py --switch --frozen-java`. The reference toolchain is `devkitpro/devkita64`, Linux amd64 manifest `sha256:82575ea78651b530b2e232bb3799cfd1fe331514e053d5f724bb4b28191fb79d`, devkitA64 GCC 15.2.0. [Build instructions](BUILDING.md) · [Dependency sources](DEPENDENCY-SOURCES.md)

| Item | SHA-256 |
|---|---|
| AArch64 ELF | `190f91759d08888923bf76b78ce62bd6f9be30e9a3eaf1d5376898a076a499d1` |
| Rebuilt NRO (not a release asset) | `0bbb88de17ab8751dbaf03022f8e5c8317512eff3e8db7e081385474d4091fac` |
| Program NSO in NSP | `3fd6369ae6c7b9998612493946651f17070af9dabfac6fbb480fd87dcd3a9798` |
| PiJava-R53-fit12-Standalone.nsp (17,212,632 bytes) | `9d76c7018a32ee85844e66d27db776b219e6696ccb609b980af4372f19156885` |

The source rebuild matched both the ELF and NRO byte for byte. The standalone homebrew NSP uses the same application program and 353 production RomFS files. Packaging may use randomness, so the distributed NSP hash identifies that file, not every possible repack. No Nintendo signature or physical-device validation is claimed. To verify a clean checkout, run `python3 -B tools/verify_source_manifest.py` before building.

## 0.2.130-R53-f3d-V8-input

The production sources, frozen Java classes and build resources on this branch come from the V8 input delivery at local commit `ae2dc416f263dda08d73eea85bd5d7f470d3b520`, based on `2706e60533e580e60cc49abadcb1460b1ecc2062`. The source archive SHA-256 is `40d6cfc340cf0633438cb1ea863927dfd8a6b9c1764735a428a5f1e9831abe34`. Shell and Python scripts use LF in the public checkout. The source manifest records the corresponding Switch NRO hash.

## 0.2.130-R53-fix

The public checkout and source download use the production C++ and Java files, included API bytecode, shaders, ROMFS inputs, and published assets from the verified R53-fix package. This follows the repository's public-source layout and adds the current bilingual introductions. The engineering handoff archive had SHA-256 `89f4981080dc13383c1e1b3e6632fde0433e06a6866b730b67bad641d717a126`.

The Switch GPU NRO and standalone NSP are the verified release binaries. Both use the same ELF and the same 353 production ROMFS files, including the 337 current Java API classes. The embedded NRO SHA-256 in the public manifest is `9a21349d266ef76288765f9e291c2d88378f3564eed67fa805db5deffef9f5c3`. [Release and validation notes](R53-fix.md)

`SOURCE-MANIFEST.json` and `SHA256SUMS` describe the public source tree. Verify the extracted release ZIP or a clean Git checkout with automatic line-ending conversion disabled.

```sh
python3 -B tools/verify_source_manifest.py
```

## Earlier R51 import

The R51 update used the maintainer-supplied `PiJava-第51轮-完整源码.tar.gz`, SHA-256 `3db446960d372a8418596b5256aae55bc53e56172ac57d629b90ea4c42b48d15`. The handoff identified local commit `f0146795d01692f5c916c68ebdf93c58c008cf67`. The original public history retains its source, assets, licenses, and accompanying documentation. [R51 notes](R51.md)
