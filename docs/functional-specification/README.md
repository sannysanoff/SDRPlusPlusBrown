# SDR++ Brown functional specification

Read `specification.txt` for the approved-scope specification. The complete self-contained user-capability document and the 138-file / 4,296-condition register are generated artifacts in the shared common-volume documentation directory (`final/documentation/index.html` within that artifact root); they are intentionally not committed because the managed repository pre-commit guard rejects files above 200 KiB.

The approved feature-mapped register contains 138 files and 4,296 conditions across 37 user features. The complete static inventory contains 632 files and 17,761 conditions; 494 inventory-only files and 13,465 conditions are excluded from the detailed register.

Approved scope includes HL2, Airspy discovery, SDR++ server connection, RTL-SDR, Brown Audio including microphone, TX functionality, and CW decoding as one user feature. CW beat-tone reception and TinyCW are consolidated into that single feature. FT8 and all other decoder modules, other specific radios/sinks, WebSDR view, and known specific-radio core support files remain excluded or inventory-only. Other complex features are summarized at user-feature level rather than promoted as separate algorithm narratives.

The detailed register definition is `work/review-fix-scope.json` in the same shared artifact root. Source-backed operational notes and CW reachability are in `specification.txt`; validation is performed against the committed tip and artifact hashes in the separate test report.

Documentation only: no application source changes, build, deployment, end-to-end tests, database tables, or live-environment access.
