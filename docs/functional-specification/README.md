# SDR++ Brown functional specification

Shared handoff root: `/common-volume/sdrpp-functional-spec/`. Open `final/documentation/index.html` for the complete self-contained user guide.

Exact final branch-tip provenance is recorded in the HTML test report; origin/master is only a comparison base.

Complete current inventory: 858 files and 37,212 conditions, including 3,307 preprocessor conditions.
Scoped feature-mapping basis: 633 files and 17,782 conditions; it is not the complete inventory.
Reconciliation to complete: +225 files and +19,430 conditions; the unscoped remainder has 225 files and 19,430 conditions, including 3,307 preprocessor conditions.
Detailed handoff: 66 feature sections from a 67-feature catalog; only Multi-receiver WebSDR view is excluded. TinyCW is one user feature.
Rendered condition coverage: 10,919 rendered condition instances across 278 file-feature occurrences and 234 unique files; 6,943 source-condition instances; 6,922 unique by path/line/kind; 6,926 unique by path/line/kind/condition.

Validation report: recorded in the shared handoff.
Self-contained HTML: `final/documentation/index.html`.
Condition fidelity: general quoted literals are preserved; network-related literals are redacted. Two legacy HTTP placeholder rows now use the actual source values 0, "http", and "https".
Documentation only: no application source changes, build, deployment, end-to-end tests, database tables, or live/production access.