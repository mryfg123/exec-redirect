#!/bin/sh
# Integration tests for libexec_redirect.
#
# Every test runs a script through $ER_RUN, a tiny exec(3) front end, so the
# exec call that triggers the redirection happens in a process that really
# has the library preloaded.

set -u

: "${ER_LIB:?ER_LIB must point at the test library}"
: "${ER_PREFIX:?ER_PREFIX must be a writable directory}"
: "${ER_RUN:?ER_RUN must point at the erun helper}"

checks=0
failures=0
work=$(mktemp -d "${TMPDIR:-/tmp}/er-tests.XXXXXX") || exit 1
trap 'rm -rf "$work"' EXIT HUP INT TERM

pass() { checks=$((checks + 1)); printf 'ok   %s\n' "$1"; }
failed() {
	checks=$((checks + 1))
	failures=$((failures + 1))
	printf 'FAIL %s\n' "$1"
	shift
	[ $# -gt 0 ] && printf '     %s\n' "$@"
}

run_redirected() { LD_PRELOAD="$ER_LIB" "$@"; }

# ---------------------------------------------------------------- fixtures

mkdir -p "$ER_PREFIX/bin" "$work/bin" || exit 1
ln -sf /bin/sh "$ER_PREFIX/bin/sh"
env_bin=$(command -v env || echo /usr/bin/env)
ln -sf "$env_bin" "$ER_PREFIX/bin/env"
# erprobe exists only inside the prefix: reaching it proves the redirect.
ln -sf /bin/echo "$ER_PREFIX/bin/erprobe"

cat > "$work/fidelity.sh" <<'EOF'
#!/bin/sh
printf '%s|' "$0" "$@"
echo
EOF

cat > "$work/env.sh" <<'EOF'
#!/usr/bin/env sh
printf 'env:%s\n' "$0"
EOF

cat > "$work/env-s.sh" <<'EOF'
#!/usr/bin/env -S sh -e
echo env-s-ok
EOF

cat > "$work/probe" <<'EOF'
#!/usr/bin/erprobe
probe-body
EOF

cat > "$work/notexec.sh" <<'EOF'
#!/bin/sh
echo should-not-run
EOF

cat > "$work/nointerp" <<'EOF'
#!/no/such/interpreter
echo should-not-run
EOF

cat > "$work/noargs.sh" <<'EOF'
#!/bin/sh
echo noargs-ok
EOF

chmod +x "$work/fidelity.sh" "$work/env.sh" "$work/env-s.sh" "$work/probe" \
	"$work/nointerp" "$work/noargs.sh"
chmod -x "$work/notexec.sh"

printf '#!%s/bin/sh\necho prefixed-ok\n' "$ER_PREFIX" > "$work/prefixed"
chmod +x "$work/prefixed"

# ------------------------------------------------------- behaviour fidelity

out_redirected=$(run_redirected "$ER_RUN" "$work/fidelity.sh" a "b c" 汉字 2>&1)
rc_redirected=$?
out_plain=$(env -u LD_PRELOAD "$ER_RUN" "$work/fidelity.sh" a "b c" 汉字 2>&1)
rc_plain=$?

if [ "$out_redirected" = "$out_plain" ] && [ $rc_redirected -eq $rc_plain ]; then
	pass "#/bin/sh script behaves exactly as without the library"
else
	failed "#/bin/sh script behaves exactly as without the library" \
		"redirected: $out_redirected ($rc_redirected)" \
		"plain:      $out_plain ($rc_plain)"
fi

case $out_redirected in
*"$work/fidelity.sh|a|b c|汉字|") pass "\$0 and argv are preserved" ;;
*) failed "\$0 and argv are preserved" "got: $out_redirected" ;;
esac

out_redirected=$(run_redirected "$ER_RUN" "$work/env.sh" 2>&1)
out_plain=$(env -u LD_PRELOAD "$ER_RUN" "$work/env.sh" 2>&1)
if [ "$out_redirected" = "$out_plain" ] && [ -n "$out_redirected" ]; then
	pass "#/usr/bin/env script behaves exactly as without the library"
else
	failed "#/usr/bin/env script behaves exactly as without the library" \
		"redirected: $out_redirected" "plain: $out_plain"
fi

if env -S true true >/dev/null 2>&1; then
	out=$(run_redirected "$ER_RUN" "$work/env-s.sh" 2>&1)
	case $out in
	*env-s-ok*) pass "#/usr/bin/env -S keeps the argument list intact" ;;
	*) failed "#/usr/bin/env -S keeps the argument list intact" "got: $out" ;;
	esac
fi

out=$(run_redirected "$ER_RUN" "$work/noargs.sh" 2>&1)
case $out in
*noargs-ok*) pass "script without arguments runs" ;;
*) failed "script without arguments runs" "got: $out" ;;
esac

# ------------------------------------------------------- actual redirection

out=$(run_redirected "$ER_RUN" "$work/probe" arg1 2>&1)
rc=$?
if [ $rc -eq 0 ] && [ -n "$out" ]; then
	pass "interpreter that only exists in the prefix is found"
else
	failed "interpreter that only exists in the prefix is found" \
		"rc=$rc out=$out"
fi

env -u LD_PRELOAD "$ER_RUN" "$work/probe" >/dev/null 2>&1
rc=$?
if [ $rc -ne 0 ]; then
	pass "same script fails without the library (control)"
else
	failed "same script fails without the library (control)"
fi

out=$(run_redirected "$ER_RUN" "$work/prefixed" 2>&1)
case $out in
*prefixed-ok*) pass "already prefixed shebang is executed by the kernel" ;;
*) failed "already prefixed shebang is executed by the kernel" "got: $out" ;;
esac

# ------------------------------------------------------- error behaviour

run_redirected "$ER_RUN" "$work/notexec.sh" >/dev/null 2>&1
rc_redirected=$?
env -u LD_PRELOAD "$ER_RUN" "$work/notexec.sh" >/dev/null 2>&1
rc_plain=$?
if [ $rc_redirected -eq $rc_plain ] && [ $rc_redirected -ne 0 ]; then
	pass "non executable script still fails (EACCES) "
else
	failed "non executable script still fails (EACCES)" \
		"redirected rc=$rc_redirected plain rc=$rc_plain"
fi

msg_redirected=$(run_redirected "$ER_RUN" "$work/nointerp" 2>&1)
rc_redirected=$?
msg_plain=$(env -u LD_PRELOAD "$ER_RUN" "$work/nointerp" 2>&1)
rc_plain=$?
if [ $rc_redirected -eq $rc_plain ] && [ "$msg_redirected" = "$msg_plain" ]; then
	pass "missing interpreter reports the original error"
else
	failed "missing interpreter reports the original error" \
		"redirected: $msg_redirected ($rc_redirected)" \
		"plain:      $msg_plain ($rc_plain)"
fi

out=$(_EXEC_REDIRECT_DISABLE=1 run_redirected "$ER_RUN" "$work/probe" 2>&1)
rc=$?
if [ $rc -ne 0 ]; then
	pass "_EXEC_REDIRECT_DISABLE=1 turns redirection off"
else
	failed "_EXEC_REDIRECT_DISABLE=1 turns redirection off" "got: $out"
fi

# ------------------------------------------------------- recursion guard

printf '#!/usr/bin/loop-b\n' > "$ER_PREFIX/bin/loop-a"
printf '#!/usr/bin/loop-a\n' > "$ER_PREFIX/bin/loop-b"
chmod +x "$ER_PREFIX/bin/loop-a" "$ER_PREFIX/bin/loop-b"

if command -v timeout >/dev/null 2>&1; then
	timeout 10 env LD_PRELOAD="$ER_LIB" "$ER_RUN" "$ER_PREFIX/bin/loop-a" \
		>/dev/null 2>&1
	rc=$?
	if [ $rc -ne 124 ]; then
		pass "mutually recursive interpreters terminate"
	else
		failed "mutually recursive interpreters terminate" "timed out"
	fi
	rm -f "$ER_PREFIX/bin/loop-a" "$ER_PREFIX/bin/loop-b"
else
	rm -f "$ER_PREFIX/bin/loop-a" "$ER_PREFIX/bin/loop-b"
fi

# ------------------------------------------------------- posix_spawn path

if command -v python3 >/dev/null 2>&1; then
	out=$(LD_PRELOAD="$ER_LIB" python3 -c '
import subprocess, sys
sys.exit(subprocess.call([sys.argv[1]]))
' "$work/probe" 2>&1)
	rc=$?
	if [ $rc -eq 0 ]; then
		pass "redirection also happens for posix_spawn()"
	else
		failed "redirection also happens for posix_spawn()" "rc=$rc out=$out"
	fi
fi

# ---------------------------------------------------------------- summary

printf '%d checks, %d failure(s)\n' "$checks" "$failures"
[ "$failures" -eq 0 ] || exit 1
exit 0
