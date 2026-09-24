#!/bin/sh

set -eu

SCRIPT_DIR=$(CDPATH= cd "$(dirname "$0")" && pwd)
ROOT=$(CDPATH= cd "$SCRIPT_DIR/.." && pwd)

is_release_version() {
	case "$1" in
		v*) version=${1#v} ;;
		*) return 1 ;;
	esac
	is_semver "$version"
}

is_semver() {
	printf '%s\n' "$1" | awk '
function numeric(value) {
	return value ~ /^(0|[1-9][0-9]*)$/
}
function identifiers(value, allow_leading_zero, count, item, i) {
	if (value == "") return 0
	count = split(value, item, /\./)
	for (i = 1; i <= count; i++) {
		if (item[i] == "" || item[i] !~ /^[0-9A-Za-z-]+$/) return 0
		if (!allow_leading_zero && item[i] ~ /^[0-9]+$/ && !numeric(item[i])) return 0
	}
	return 1
}
BEGIN {
	if ((getline version) <= 0 || version == "") exit 1
	build_count = split(version, build, /\+/)
	if (build_count > 2) exit 1
	if (build_count == 2 && !identifiers(build[2], 1)) exit 1
	dash = index(build[1], "-")
	core = build[1]
	if (dash > 0) {
		core = substr(build[1], 1, dash - 1)
		pre_text = substr(build[1], dash + 1)
		if (!identifiers(pre_text, 0)) exit 1
	}
	core_count = split(core, part, /\./)
	if (core_count != 3) exit 1
	for (i = 1; i <= 3; i++) if (!numeric(part[i])) exit 1
}'
}

numeric_version() {
	value=$1
	value=${value%%[-+]*}
	printf '%s\n' "$value"
}

resolve() {
	FULL=
	NUMERIC=
	COMMIT=unknown
	git_root=$(git -C "$ROOT" rev-parse --show-toplevel 2>/dev/null || true)
	if [ -n "$git_root" ] && [ "$(CDPATH= cd "$git_root" && pwd)" = "$(CDPATH= cd "$ROOT" && pwd)" ]; then
		commit=$(git -C "$ROOT" rev-parse --verify HEAD 2>/dev/null || true)
		if [ -n "$commit" ]; then
			COMMIT=$(git -C "$ROOT" rev-parse --short=12 HEAD 2>/dev/null || printf unknown)
			best_distance=
			best_version=
			for tag in $(git -C "$ROOT" tag --merged HEAD 2>/dev/null); do
				is_release_version "$tag" || continue
				version=${tag#v}
				distance=$(git -C "$ROOT" rev-list --count "$tag..HEAD" 2>/dev/null || continue)
				case "$best_distance" in
					'') choose=yes ;;
					*) if [ "$distance" -le "$best_distance" ]; then choose=yes; else choose=no; fi ;;
				esac
				if [ "$choose" = yes ]; then
					best_distance=$distance
					best_version=$version
				fi
			done
			if [ -n "$best_version" ]; then
				if [ "$best_distance" -eq 0 ]; then
					FULL=$best_version
				else
					FULL=${best_version}-dev.${best_distance}+g${COMMIT}
				fi
			else
				count=$(git -C "$ROOT" rev-list --count HEAD 2>/dev/null || printf 0)
				FULL=0.0.0-dev.${count}+g${COMMIT}
			fi
			NUMERIC=$(numeric_version "$FULL")
			return
		fi
	fi
	if [ -f "$ROOT/.termage-version" ]; then
		stamp=$(cat "$ROOT/.termage-version")
		if is_semver "$stamp"; then
			FULL=${stamp#v}
			NUMERIC=$(numeric_version "$FULL")
			return
		fi
	fi
	FULL=0.0.0-dev
	NUMERIC=0.0.0
}

write_generated() {
	path=$1
	shift
	tmp=${path}.tmp.$$
	trap 'rm -f "$tmp"' 0 HUP INT TERM
	generate_content "$@" > "$tmp"
	if [ -f "$path" ] && cmp -s "$tmp" "$path"; then
		rm -f "$tmp"
	else
		mv "$tmp" "$path"
	fi
	trap - 0 HUP INT TERM
}

generate_content() {
	kind=$1
	version=$2
	NUMERIC=$(numeric_version "$version")
	major=${NUMERIC%%.*}
	remainder=${NUMERIC#*.}
	minor=${remainder%%.*}
	patch=${remainder#*.}
	case "$kind" in
		c-header)
			cat <<EOF
#ifndef TERMAGE_VERSION_GENERATED_H
#define TERMAGE_VERSION_GENERATED_H

#define TERMAGE_VERSION_MAJOR $major
#define TERMAGE_VERSION_MINOR $minor
#define TERMAGE_VERSION_PATCH $patch
#define TERMAGE_VERSION_STRING "$version"

#endif
EOF
			;;
		rust-module)
			cat <<EOF
pub const TERMAGE_VERSION_MAJOR: u32 = $major;
pub const TERMAGE_VERSION_MINOR: u32 = $minor;
pub const TERMAGE_VERSION_PATCH: u32 = $patch;
pub const TERMAGE_VERSION_STRING: &str = "$version";
EOF
			;;
		go-module)
			cat <<EOF
//go:build unix && termage_version_generated

package termage

/*
#cgo CFLAGS: -DTERMAGE_VERSION_FROM_GENERATED
*/
import "C"

const generatedVersion = "$version"
EOF
			;;
		*)
			printf 'error: unsupported generated version module: %s\n' "$kind" >&2
			exit 2
			;;
	esac
}

command=${1:-full}
case "$command" in
	full|numeric|major|minor|patch|commit|fallback|exact-tag)
		resolve
		case "$command" in
			full) printf '%s\n' "$FULL" ;;
			numeric) printf '%s\n' "$NUMERIC" ;;
			major) printf '%s\n' "${NUMERIC%%.*}" ;;
			minor) remainder=${NUMERIC#*.}; printf '%s\n' "${remainder%%.*}" ;;
			patch) remainder=${NUMERIC#*.}; printf '%s\n' "${remainder#*.}" ;;
			fallback) printf '%s\n' '0.0.0-dev' ;;
			commit) printf '%s\n' "$COMMIT" ;;
			exact-tag)
				exact_tag=
				for tag in $(git -C "$ROOT" tag --points-at HEAD 2>/dev/null); do
					if is_release_version "$tag"; then exact_tag=$tag; fi
				done
				if [ -n "$exact_tag" ]; then printf '%s\n' "$exact_tag"; else exit 1; fi
				;;
		esac
		;;
	generate)
		kind=${2:-}
		path=${3:-}
		if [ -z "$kind" ] || [ -z "$path" ]; then
			printf '%s\n' 'usage: version.sh generate c-header|rust-module|go-module path [version]' >&2
			exit 2
		fi
		if [ -n "${4:-}" ]; then
			version=$4
			if ! is_semver "$version"; then
				printf 'error: invalid version: %s\n' "$version" >&2
				exit 2
			fi
		else
			resolve
			version=$FULL
		fi
		write_generated "$path" "$kind" "$version"
		;;
	*)
		printf 'error: unsupported version query: %s\n' "$command" >&2
		exit 2
		;;
esac
