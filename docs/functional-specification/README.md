# SDR++ Brown functional specification

Shared handoff artifacts are indexed by `final/documentation/README.md`. Open `final/documentation/index.html` for the complete self-contained user guide.

Detailed scope: 68 files and 3,262 conditions, including 117 preprocessor conditions.

Inventory-only: 790 files and 33,950 conditions, including 3,190 preprocessor conditions.

Complete static inventory: 858 files and 37,212 conditions, including 3,307 preprocessor conditions.

Scoped user features: 7; core beat-tone reception and TinyCW are one CW feature.

Scope detail is limited to HL2, Airspy discovery, SDR++ server connection, RTL-SDR, Brown Audio sink/microphone, TX, and CW as one user feature.

Shared UX covers waterfall clicks, the frequency selector, waterfall controls, and constellation/recovered-symbol display during digital-mode tuning before symbol decode.

The 28 TETRA .c files are inventory-only; tinycw_fastcw.c is in detailed TinyCW scope; the three osa103 tool files are external_dependency inventory-only rows.

Exact final branch-tip provenance and the validation report path are recorded in `final/documentation/README.md`; origin/master is only a comparison base.

Static regression validation: `python3 docs/functional-specification/validate_specification.py --help`.

Documentation only: no application source changes, build, deployment, end-to-end tests, database tables, or live-environment access.
