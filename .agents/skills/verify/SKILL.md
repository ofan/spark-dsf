---
name: verify
description: Verify spark-dsf changes through local user-facing behavior and a negative case before reporting completion.
---

From a clean checkout use Python 3. Run `scripts/check.sh`. Use
an ignored `.tmp/` for local scratch (`mkdir -p .tmp; export TMPDIR="$PWD/.tmp"`).

From `ds41f-4xgx10-switchless/engine/comm/tests`, run `python3 race_model.py`
and `python3 seg_model.py`. Show the modeled counterexample for unfixed reduce-scatter,
zero errors with the fix and zero bad segment cases. These are offline models;
explicitly mark GPU application execution unverified. Do not launch on serving nodes.

Exercise the part that actually changed. Report each command, its exit code and
short redacted output or a screenshot outside Git. Separate pass, failure and
unavailable prerequisites. Never substitute a smoke result for an untested flow.
