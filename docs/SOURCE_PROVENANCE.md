# Public source provenance

The **0.2.130 R51** update uses the maintainer-supplied `PiJava-第51轮-完整源码.tar.gz`. Its SHA-256 is `3db446960d372a8418596b5256aae55bc53e56172ac57d629b90ea4c42b48d15`, and the handoff identifies local source commit `f0146795d01692f5c916c68ebdf93c58c008cf67`.

The public update preserves the archive bytes for production C++ and Java source, shaders, RomFS, assets, third-party sources, and imported build tools. The public commit extends the existing GitHub history and carries forward its GPL license, notices, and public documentation.

The production tree includes the 337 current Java API classes and the 332 classes used to recognize compatible older snapshots. Test fixtures and historical engineering records are part of the handoff archive. [R51 notes](R51.md)

`SOURCE-MANIFEST.json` and `SHA256SUMS` describe the public tree. Run `python3 -B tools/verify_source_manifest.py` in a clean checkout to verify its files.
