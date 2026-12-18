#!/bin/sh
# name: spark-dsf-check
# desc: Python 3; offline ring synchronization and partition models
# usage: scripts/check.sh [--help]
# tags: test offline
set -eu
case ${1-} in
    --help) echo 'Python 3; offline ring synchronization and partition models'; exit 0 ;;
    '') ;;
    *) echo 'Usage: scripts/check.sh [--help]' >&2; exit 2 ;;
esac
cd "$(dirname "$0")/.."
export TMPDIR="$PWD/.tmp/check" PYTHONDONTWRITEBYTECODE=1
mkdir -p "$TMPDIR"
cd ds41f-4xgx10-switchless/engine/comm/tests
python3 race_model.py
python3 seg_model.py
echo 'spark-dsf: fast checks passed'
