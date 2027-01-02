#!/usr/bin/env bash
# The lane and camera files the app ships with, as the engine's tools take them.
here=$(cd "$(dirname "$0")" && pwd); s=${REPO:-$(cd "$here/.." && pwd)}/app/src/main/assets/roadside
echo "$s/uk-cameras.tsv,$s/uk-lanes.tsv,$s/uk-lane-links.tsv,$s/uk-lanes-checked.tsv,$s/uk-lanes-reviewed.tsv"
