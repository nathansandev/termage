#!/bin/sh

set -eu

ROOT=$(CDPATH= cd "$(dirname "$0")/.." && pwd)
TMP=${TMPDIR:-/tmp}/termage-version-test.$$
mkdir -p "$TMP/bin" "$TMP/repository/scripts"
cp "$ROOT/scripts/version.sh" "$TMP/repository/scripts/version.sh"
RESOLVER=$TMP/repository/scripts/version.sh
trap 'rm -rf "$TMP"' 0 HUP INT TERM

cat > "$TMP/bin/git" <<'EOF'
#!/bin/sh

case "$*" in
	*"rev-parse --show-toplevel"*)
		[ "${TEST_GIT_AVAILABLE:-yes}" = yes ] || exit 1
		printf '%s\n' "$TEST_GIT_ROOT"
		;;
	*"rev-parse --verify HEAD"*)
		[ "${TEST_GIT_AVAILABLE:-yes}" = yes ] || exit 1
		printf '%s\n' 0123456789abcdef0123456789abcdef01234567
		;;
	*"rev-parse --short=12 HEAD"*)
		printf '%s\n' 0123456789ab
		;;
	*"tag --merged HEAD"*)
		printf '%s\n' "${TEST_TAGS:-}"
		;;
	*"tag --points-at HEAD"*)
		printf '%s\n' "${TEST_EXACT_TAGS:-}"
		;;
	*"rev-list --count HEAD"*)
		printf '%s\n' "${TEST_COMMIT_COUNT:-0}"
		;;
	*"rev-list --count "*"..HEAD"*)
		printf '%s\n' "${TEST_DISTANCE:-0}"
		;;
	*)
		printf 'unexpected Git query: %s\n' "$*" >&2
		exit 2
		;;
esac
EOF
chmod +x "$TMP/bin/git"

expect() {
	query=$1
	want=$2
	shift 2
	got=$(env PATH="$TMP/bin:$PATH" TEST_GIT_ROOT="$TMP/repository" \
		"$@" sh "$RESOLVER" "$query")
	if [ "$got" != "$want" ]; then
		printf 'error: %s returned %s, expected %s\n' "$query" "$got" "$want" >&2
		exit 1
	fi
}

expect full 1.2.3 env TEST_TAGS=v1.2.3 TEST_EXACT_TAGS=v1.2.3 TEST_DISTANCE=0
expect exact-tag v1.2.3 env TEST_TAGS=v1.2.3 TEST_EXACT_TAGS=v1.2.3 TEST_DISTANCE=0
printf '%s\n' unrelated > "$TMP/repository/untracked-file"
expect full 1.2.3 env TEST_TAGS=v1.2.3 TEST_EXACT_TAGS=v1.2.3 TEST_DISTANCE=0
expect full '1.2.3-dev.4+g0123456789ab' env TEST_TAGS=v1.2.3 TEST_DISTANCE=4
expect numeric 1.2.3 env TEST_TAGS=v1.2.3 TEST_DISTANCE=4
expect full '1.2.3-rc.1' env TEST_TAGS=v1.2.3-rc.1 TEST_DISTANCE=0
expect full '0.0.0-dev.19+g0123456789ab' env TEST_TAGS='release-0.2.0 v01.2.3' TEST_COMMIT_COUNT=19
expect commit 0123456789ab env TEST_TAGS=v1.2.3 TEST_DISTANCE=4

expect full 0.0.0-dev env TEST_GIT_AVAILABLE=no
expect commit unknown env TEST_GIT_AVAILABLE=no
printf '%s\n' 2.3.4 > "$TMP/repository/.termage-version"
expect full 2.3.4 env TEST_GIT_AVAILABLE=no
printf '%s\n' invalid > "$TMP/repository/.termage-version"
expect full 0.0.0-dev env TEST_GIT_AVAILABLE=no

printf '%s\n' 'version resolver checks passed'
