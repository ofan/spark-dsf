# Project instructions

## Long sessions

Run `scripts/check.sh` from the root (Python 3). Done means the changed user flow
and a failing case were exercised with `$verify`, the fast check and all applicable
project checks passed, and the report includes actual output and exit codes.
Reject reports that omit check output. Fast checks are not release approval.

The coordinator counts toward the three-thread limit here. Use at most two direct
children, no grandchildren and disjoint files. Ask before
external actions not already explicitly authorized. Leave acceptance tests, baselines,
check scripts, hooks, review policy and CI untouched during implementation; they
judge the work. Before merge use one independent review against the trusted
`REVIEW.md`; fix each finding or record why it was closed. No new merge or release gate.
