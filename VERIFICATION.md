# Torqwave Verification-by-Design Security Report

This document summarizes the untrusted-input threat ranking, automated variant-hunting
findings, real security patches, ASan/UBSan security invariant contracts, and pre-merge
gate implemented on branch `feat/verification-by-design-gate`.

## 1. Top 5 Untrusted-Input Entry Points Ranked by Blast Radius

| Rank | Surface | File(s) | Primary Risk Classes |
| :---: | :--- | :--- | :--- |
| 1 | `.dawproject` ZIP + XML + Plugin State Importer | `Source/DawProjectImport.cpp` | ZIP bomb size-limit underflow, arbitrary local file disclosure via `<State>` / audio path traversal, symlink escape |
| 2 | FL Studio `.flp` + Zipped Loop Package Importer | `Source/FlpImport.cpp` | Uncontained macro/relative sample path resolution, ungated absolute host disk reads, streaming byte-cap underflow |
| 3 | SFZ Multisample Instrument Importer | `Source/SfzImport.cpp` | Path traversal (`../`), absolute paths, and symlink escapes in `sample=` / `default_path=` opcodes |
| 4 | ADM BWF / Immersive Audio Chunk Parser | `Source/AdmBwf.cpp` | Binary chunk length bounds, numeric string conversion, scratch buffer sizing |
| 5 | Native Instruments / SF2 / Massive X Binary Importers | `Source/Sf2Import.cpp`, `Source/MassiveXImport.cpp`, `Source/DrumKitImport.cpp` | Untrusted binary offsets, shift widths, and allocation caps |

## 2. Automated Variant-Hunter Findings (Before vs. After)

Scanning **546 C/C++ files** across `Source/` and `TorqCore/` with `Scripts/variant_hunt.py`:

- **Baseline on `main` (`v0.28.2`):** **10 high-severity true-positive findings** across 6 root bugs/variants:
  1. `Source/DawProjectImport.cpp:1323` (`UNSIGNED_SUB_UNDERFLOW`): `totalUncompressed > maxZipTotalBytes - e.uncompressedSize` underflowed `uint64_t` whenever a `uint32_t` entry exceeded `2 GiB` (up to `4 GiB - 1`), completely bypassing the 2 GiB ZIP bomb cap.
  2. `Source/FlpImport.cpp:4688` (`UNSIGNED_SUB_UNDERFLOW`): same unsigned subtraction pattern on streaming decompression (`extractedBytes > maxZipTotalBytes - ugot`).
  3. `Source/DawProjectImport.cpp:1659` (`UNCONTAINED_IMPORTER_CHILD_PATH`): `extractedDir.getChildFile(dev.statePath)` lacked safe-relative and canonical containment checks even when `options.allowExternalDiskPaths == false`, enabling arbitrary local file disclosure into plugin state XML.
  4. `Source/DawProjectImport.cpp:2018` (`UNCONTAINED_IMPORTER_CHILD_PATH`): sibling variant in `resolveAudioFile()` (`!isExternal`).
  5. `Source/FlpImport.cpp:1601,1613,1615,1623,1630,1633` (`UNCONTAINED_IMPORTER_CHILD_PATH` + `allowHostFlScan` bypass): uncontained macro/directory `getChildFile()` lookups plus ungated absolute host disk reads even when `allowHostFlScan == false`.
  6. `Source/SfzImport.cpp:215` (`UNCONTAINED_IMPORTER_CHILD_PATH`): `baseFolder.getChildFile(rel)` allowed `../`, absolute paths, and symlinks to escape `baseFolder`.
- **Additional defense-in-depth hardening:**
  - `isSafeRelativeArchivePath()` now rejects control characters (`< 0x20`) across the entire path string (not just segment starts).
  - `DawProjectImport::importFile()` now skips symbolic-link ZIP entries, enforces overflow-safe running extracted byte caps, and resolves output destinations via `resolveContainedChild()`.
  - `resolveContainedChild()` enforces both `isAChildOf()` and `std::filesystem::weakly_canonical()` prefix containment to block symlink escapes.
- **Post-fix scan (`feat/verification-by-design-gate`):** **0 findings** across 546 C/C++ files.

## 3. Deterministic Fail-Closed Gate (`Scripts/verify_security.sh`)

Run locally or in CI (`.github/workflows/security-gate.yml`):

```bash
bash Scripts/verify_security.sh
```

Verified locally on macOS Apple Silicon (53s end-to-end):
- `Scripts/variant_hunt.py`: **546 files scanned, 0 findings**.
- `torqwave_security_invariants` (ASan + UBSan): **6/6 contracts passed** (`dawproject_zip_bomb_fixture_patched`, `dawproject_zip_3gib_underflow_rejected`, `dawproject_benign_archive_parity`, `dawproject_audio_traversal_abs_symlink_blocked`, `flp_untrusted_absolute_host_path_blocked`, `sfz_traversal_abs_symlink_blocked`).
- ASan + UBSan fuzz smoke pass (`fuzz_dawproject`, `fuzz_flp_import`, `fuzz_sampler_importers`, `fuzz_adm_bwf`): **0 crashes**.
- Secret/hygiene scan: **0 leaks**.
