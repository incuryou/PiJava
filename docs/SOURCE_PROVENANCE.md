# Public source provenance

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
